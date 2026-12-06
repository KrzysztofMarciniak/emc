/* term.c - raw terminal, event pump, key decoding. */
#include "core.h"

static void on_sig(int s)
{
    (void)s;
    raw_off();
    _exit(1);
}

void raw_on(void)
{
    struct termios t;
    if (tcgetattr(0, &orig) == -1) die("not a tty");
    t = orig;
    t.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    t.c_oflag &= ~(OPOST);
    t.c_cflag |= CS8;
    t.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 1;
    tcsetattr(0, TCSAFLUSH, &t);
    write(1, "\x1b[?1049h", 8);
    raw_flag = 1;
    atexit(raw_off);
    signal(SIGSEGV, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGHUP, on_sig);
}

int rdt(void)
{
    unsigned char c;
    struct pollfd p;
    int r;
    if (tin < 0) return -1;
    if (tin != 0) {                     /* socket: no VTIME, so time out here */
        p.fd = tin; p.events = POLLIN; p.revents = 0;
        if (poll(&p, 1, 50) <= 0) return -1;
    }
    r = (int)read(tin, &c, 1);
    if (r == 0 && tin != 0) { detach_client(); return -1; }
    if (r < 0 && tin != 0 && errno != EINTR && errno != EAGAIN) detach_client();
    return r == 1 ? (int)c : -1;
}

/* one event round: waits <=100ms on stdin + watched fds. returns a key,
 * or -1 after servicing watchers / idle hooks (never while prompting). */
int pump(void)
{
    struct pollfd p[10];
    int fds[8], i, k, n, c, nw = nwatch;

    p[0].fd = tin; p[0].events = POLLIN; p[0].revents = 0;   /* -1: ignored */
    p[nw + 1].fd = listen_fd; p[nw + 1].events = POLLIN; p[nw + 1].revents = 0;
    for (i = 0; i < nw; i++) {
        fds[i] = watches[i].fd;
        p[i + 1].fd = fds[i]; p[i + 1].events = POLLIN; p[i + 1].revents = 0;
    }
    n = poll(p, (nfds_t)(nw + 2), 100);
    if (n > 0 && listen_fd >= 0 && (p[nw + 1].revents & POLLIN)) srv_accept();
    if (!prompting && n > 0) {
        for (i = 0; i < nw; i++) {
            if (!(p[i + 1].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            for (k = 0; k < nwatch; k++)
                if (watches[k].fd == fds[i]) { undo_begin(0); watches[k].fn(fds[i]); break; }
        }
    }
    if (n > 0 && tin >= 0 && (p[0].revents & (POLLIN | POLLHUP))) {
        c = rdt();
        if (c >= 0) return c;
    }
    if (!prompting && n == 0)
        for (i = 0; i < nidle; i++) { undo_begin(0); idles[i](); }
    if (!prompting && need_redraw) refresh();
    return -1;
}

int rd(void)
{
    int c;
    while ((c = pump()) < 0)
        ;
    return c;
}

/* arrows/home/end/del/pgup/pgdn are mapped to their emacs keys */
int read_key(void)
{
    int c = rd(), d, e, f;
    if (c != 27) return c;
    d = rdt();
    if (d < 0) return 27;
    if (d == '[') {
        e = rdt();
        if (e >= '0' && e <= '9') {
            f = rdt();
            if (e == '8' && f == ';') {         /* resize from the client */
                int rr = 0, cc = 0;
                while ((d = rdt()) >= '0' && d <= '9') rr = rr * 10 + d - '0';
                while ((d = rdt()) >= '0' && d <= '9') cc = cc * 10 + d - '0';
                if (rr > 3 && cc > 0) { sr = rr; sc = cc; }
                need_redraw = 1;
                refresh();
                return read_key();
            }
            if (f == ';') {             /* modified arrows: ESC [ 1 ; mod X */
                f = rdt();
                d = rdt();
                switch (d) {
                case 'A': e = C('p'); break;
                case 'B': e = C('n'); break;
                case 'C': e = C('f'); break;
                case 'D': e = C('b'); break;
                case 'H': e = C('a'); break;
                case 'F': e = C('e'); break;
                default: return 27;
                }
                return f == '2' ? SELKEY + e : e;
            }
            if (f == '~') {
                switch (e) {
                case '3': return C('d');
                case '5': return M('v');
                case '6': return C('v');
                case '1': case '7': return C('a');
                case '4': case '8': return C('e');
                }
            }
            return 27;
        }
        switch (e) {
        case 'A': return C('p');
        case 'B': return C('n');
        case 'C': return C('f');
        case 'D': return C('b');
        case 'H': return C('a');
        case 'F': return C('e');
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
