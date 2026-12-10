/* term.c - raw terminal, event pump, key decoding. */
#include "core.h"

/* a fatal signal: save every modified buffer, give the terminal back, die.
 * runs on an alternate stack so a stack overflow can be handled too. */
static void on_fatal(int s) {
        if (guard_active() && s != SIGTERM && s != SIGHUP)
                guard_jump(s); /* a script crashed: back to its guard */
        signal(s, SIG_DFL);
        recover_emergency();
        raw_off();
        if (s == SIGTERM || s == SIGHUP) _exit(128 + s);
        raise(s); /* default action: core dump, right exit status */
}

/* the watchdog found script code stuck: break out of it, if it is script code
 */
static void on_alarm(int s) {
        if (guard_active()) guard_jump(s);
}

void crash_handlers(void) {
        static char stk[64 * 1024];
        struct sigaction sa;
        stack_t ss;
        int i;
        static const int sigs[] = {SIGSEGV, SIGBUS,  SIGFPE, SIGILL,
                                   SIGABRT, SIGTERM, SIGHUP};

        ss.ss_sp    = stk;
        ss.ss_size  = sizeof stk;
        ss.ss_flags = 0;
        sigaltstack(&ss, NULL);
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = on_fatal;
        sa.sa_flags   = SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        for (i = 0; i < (int)(sizeof sigs / sizeof sigs[0]); i++)
                sigaction(sigs[i], &sa, NULL);
        sa.sa_handler = on_alarm;
        sigaction(SIGALRM, &sa, NULL);
}

void raw_on(void) {
        struct termios t;
        if (tcgetattr(0, &orig) == -1) die("not a tty");
        t = orig;
        t.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
        t.c_oflag &= ~(OPOST);
        t.c_cflag |= CS8;
        t.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
        t.c_cc[VMIN]  = 0;
        t.c_cc[VTIME] = 1;
        tcsetattr(0, TCSAFLUSH, &t);
        write(1, "\x1b[?1049h", 8);
        raw_flag = 1;
        atexit(raw_off);
}

int rdt(void) {
        unsigned char c;
        struct pollfd p;
        int r;
        if (tin < 0) return -1;
        if (tin != 0) { /* socket: no VTIME, so time out here */
                p.fd      = tin;
                p.events  = POLLIN;
                p.revents = 0;
                if (poll(&p, 1, 50) <= 0) return -1;
        }
        r = (int)read(tin, &c, 1);
        if (r == 0 && tin != 0) {
                detach_client();
                return -1;
        }
        if (r < 0 && tin != 0 && errno != EINTR && errno != EAGAIN)
                detach_client();
        return r == 1 ? (int)c : -1;
}

/* one event round: waits <=100ms on stdin + watched fds. returns a key,
 * or -1 after servicing watchers / idle hooks (never while prompting). */
/* children need the loop to wake up for writes, timeouts and reaping */
static int nproc_wait(void) { return proc_active(); }

int pump(void) {
        static struct pollfd*
            p; /* one per client, the listen socket, one per watch */
        static int *fds, pcap;
        int src[MAXCLI], i, k, n, c, nw = nwatch, ns = 0;

        guard_beat();

        if (pcap < MAXCLI + nw + 1) {
                pcap = MAXCLI + nw + 16;
                p    = (struct pollfd*)xrealloc(p, sizeof *p * (size_t)pcap);
                fds  = (int*)xrealloc(fds, sizeof *fds * (size_t)pcap);
        }

        if (daemon_mode) { /* every attached client is an input */
                for (i = 0; i < nclients; i++) src[ns++] = clients[i].fd;
        } else if (tin >= 0)
                src[ns++] = tin;
        for (i = 0; i < ns; i++) {
                p[i].fd      = src[i];
                p[i].events  = POLLIN;
                p[i].revents = 0;
        }
        p[ns].fd      = listen_fd;
        p[ns].events  = POLLIN;
        p[ns].revents = 0; /* -1: ignored */
        for (i = 0; i < nw; i++) {
                fds[i]                = watches[i].fd;
                p[ns + 1 + i].fd      = fds[i];
                p[ns + 1 + i].events  = POLLIN;
                p[ns + 1 + i].revents = 0;
        }
        n = poll(p, (nfds_t)(ns + 1 + nw), nproc_wait() ? 20 : 100);
        if (n > 0 && listen_fd >= 0 && (p[ns].revents & POLLIN)) srv_accept();
        if (!prompting && n > 0) {
                for (i = 0; i < nw; i++) {
                        if (!(p[ns + 1 + i].revents &
                              (POLLIN | POLLHUP | POLLERR)))
                                continue;
                        for (k = 0; k < nwatch; k++)
                                if (watches[k].fd == fds[i]) {
                                        undo_begin(0);
                                        guard_i(watches[k].owner, watches[k].fn,
                                                fds[i]);
                                        break;
                                }
                }
        }
        for (i = 0; n > 0 && i < ns; i++) {
                if (!(p[i].revents & (POLLIN | POLLHUP))) continue;
                tin = src[i]; /* keys of one sequence come from this client */
                c   = rdt();
                if (c >= 0) return c;
        }
        proc_tick();
        recover_tick();
        if (!prompting && n == 0)
                for (i = 0; i < nidle; i++) {
                        undo_begin(0);
                        guard_v(idles[i].owner, idles[i].fn);
                }
        if (!prompting && need_redraw) refresh();
        return -1;
}

int rd(void) {
        int c;
        while ((c = pump()) < 0);
        return c;
}

/* a typed non-ASCII character arrives as 2-4 bytes; the key is U(code point).
 * a broken or incomplete sequence is dropped, never inserted half way. */
static int utf8_key(int c) {
        char b[4];
        int need, i, d, cp;

        if (c < 0xC2 || c > 0xF4) {
                setmsg("invalid UTF-8 input dropped");
                return read_key();
        }
        need = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        b[0] = (char)c;
        for (i = 1; i < need; i++) {
                d = rdt();
                if (d < 0) break;
                b[i] = (char)d;
        }
        if (i < need || u8_dec(b, b + need, &cp) != need || cp < 0) {
                setmsg("invalid UTF-8 input dropped");
                return read_key();
        }
        return U(cp);
}

/* arrows/home/end/del/pgup/pgdn are mapped to their emacs keys */
int read_key(void) {
        int c = rd(), d, e, f;
        if (c >= 0x80) return utf8_key(c);
        if (c != 27) return c;
        d = rdt();
        if (d < 0) return 27;
        if (d == '[') {
                e = rdt();
                if (e >= '0' && e <= '9') {
                        f = rdt();
                        if (e == '8' && f == ';') { /* resize from the client */
                                int rr = 0, cc = 0;
                                while ((d = rdt()) >= '0' && d <= '9')
                                        rr = rr * 10 + d - '0';
                                while ((d = rdt()) >= '0' && d <= '9')
                                        cc = cc * 10 + d - '0';
                                if (rr > 3 && cc > 0 && daemon_mode)
                                        client_resize(tin, rr, cc);
                                need_redraw = 1;
                                refresh();
                                return read_key();
                        }
                        if (f == ';') { /* modified arrows: ESC [ 1 ; mod X */
                                f = rdt();
                                d = rdt();
                                switch (d) {
                                        case 'A':
                                                e = C('p');
                                                break;
                                        case 'B':
                                                e = C('n');
                                                break;
                                        case 'C':
                                                e = C('f');
                                                break;
                                        case 'D':
                                                e = C('b');
                                                break;
                                        case 'H':
                                                e = C('a');
                                                break;
                                        case 'F':
                                                e = C('e');
                                                break;
                                        default:
                                                return 27;
                                }
                                return f == '2' ? SELKEY + e : e;
                        }
                        if (f == '~') {
                                switch (e) {
                                        case '3':
                                                return C('d');
                                        case '5':
                                                return M('v');
                                        case '6':
                                                return C('v');
                                        case '1':
                                        case '7':
                                                return C('a');
                                        case '4':
                                        case '8':
                                                return C('e');
                                }
                        }
                        return 27;
                }
                switch (e) {
                        case 'A':
                                return C('p');
                        case 'B':
                                return C('n');
                        case 'C':
                                return C('f');
                        case 'D':
                                return C('b');
                        case 'H':
                                return C('a');
                        case 'F':
                                return C('e');
                }
                return 27;
        }
        if (d == 'O') {
                e = rdt();
                if (e == 'H') return C('a');
                if (e == 'F') return C('e');
                return 27;
        }
        return 256 + d;
}
