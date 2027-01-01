/* daemon.c - emc --daemon: the editor keeps running without a terminal and
 * listens on a unix socket. plain `emc [files]` connects to it as a thin
 * client: its keys go to the daemon, the daemon's screen output comes back.
 * any number of clients may be attached at once (MAXCLI); they all share the
 * one session, like tmux: same windows, same cursor, keys from any of them.
 * the screen is as large as the smallest client. C-x C-c detaches only the
 * client that typed it, the daemon keeps running. */
#ifdef __OpenBSD__
/* POSIX.1-2008 hides OpenBSD's SIGWINCH without BSD visibility. */
#ifndef _BSD_SOURCE
#define _BSD_SOURCE
#endif
#endif
#include "core.h"
#include <sys/wait.h>

static char spath[108];

static const char* sock_path(void) {
        const char *e = getenv("EMC_SOCKET"), *x;
        if (spath[0]) return spath;
        if (e && e[0])
                snprintf(spath, sizeof spath, "%s", e);
        else if ((x = getenv("XDG_RUNTIME_DIR")) != NULL && x[0])
                snprintf(spath, sizeof spath, "%s/emc.sock", x);
        else
                snprintf(spath, sizeof spath, "/tmp/emc-%lu/sock",
                         (unsigned long)getuid());
        return spath;
}

/* the socket's directory must be ours (and private under /tmp) */
static int dir_ok(int create) {
        char d[108], *sl;
        struct stat st;
        snprintf(d, sizeof d, "%s", sock_path());
        sl = strrchr(d, '/');
        if (!sl || sl == d) return 1;
        *sl = 0;
        if (create && mkdir(d, 0700) < 0 && errno != EEXIST) return 0;
        if (lstat(d, &st) < 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid())
                return 0;
        if (!strncmp(d, "/tmp/emc-", 9) && (st.st_mode & 077)) return 0;
        return 1;
}

int wr_all(int fd, const char* b, int n) {
        int r;
        while (n > 0) {
                r = (int)write(fd, b, (size_t)n);
                if (r < 0) {
                        if (errno == EINTR) continue;
                        if (errno == EAGAIN) {
                                usleep(1000);
                                continue;
                        }
                        return -1;
                }
                b += r;
                n -= r;
        }
        return 0;
}

static int sock_addr(struct sockaddr_un* a) {
        memset(a, 0, sizeof *a);
        a->sun_family = AF_UNIX;
        if (strlen(sock_path()) >= sizeof a->sun_path) return 0;
        strcpy(a->sun_path, sock_path());
        return 1;
}

/* fd of a live daemon, or -1 */
int sock_connect(void) {
        struct sockaddr_un a;
        int fd;
        if (!dir_ok(0) || !sock_addr(&a)) return -1;
        fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return -1;
        if (connect(fd, (struct sockaddr*)&a, sizeof a) < 0) {
                close(fd);
                return -1;
        }
        return fd;
}

/* ---------- server ---------- */

void daemon_exit(void) {
        if (daemon_mode) unlink(sock_path());
}

/* a quit signal: the socket goes away, modified buffers are saved first */
static void on_dsig(int s) {
        recover_emergency();
        unlink(spath);
        _exit(128 + s);
}

/* ---------- supervisor ----------
 * the daemon is two processes: a tiny supervisor that owns the socket, and
 * the editor as its child. if the editor dies from a signal (a crash) it is
 * started again at once; clients that connect meanwhile wait in the socket
 * backlog; the crashed editor dumped its modified buffers to the recovery
 * directory and the new one offers them (scripts/recover.c). after 3 crashes
 * within a minute the supervisor gives up. a normal quit or SIGTERM ends both.
 */
static volatile pid_t sup_child;
static volatile sig_atomic_t sup_stop;

static void sup_term(int s) {
        (void)s;
        sup_stop = 1;
        if (sup_child > 0) kill(sup_child, SIGTERM);
}

/* returns 1 in the editor process; the supervisor never returns */
static int supervise(const char* sockpath) {
        long starts[3] = {0, 0, 0}, t;
        int n          = 0, st, r, sig;
        pid_t k;

        signal(SIGHUP, SIG_IGN);
        signal(SIGTERM, sup_term);
        signal(SIGINT, sup_term);
        for (;;) {
                k = fork();
                if (k < 0) {
                        sleep(1);
                        continue;
                }
                if (k == 0) {
                        signal(SIGTERM, SIG_DFL);
                        signal(SIGINT, SIG_DFL);
                        return 1;
                }
                sup_child = k;
                while ((r = (int)waitpid(k, &st, 0)) < 0 && errno == EINTR);
                sup_child = 0;
                if (sup_stop || r < 0 || WIFEXITED(st))
                        break; /* asked to stop, or a normal quit */
                sig = WIFSIGNALED(st) ? WTERMSIG(st) : 0;
                if (sig == SIGTERM || sig == SIGINT || sig == SIGKILL ||
                    sig == SIGHUP)
                        break;
                t               = mono_ms();
                starts[n++ % 3] = t;
                if (n >= 3 && t - starts[n % 3] < 60000) {
                        fprintf(stderr,
                                "emc: editor crashed 3 times within a minute "
                                "(signal %d), giving up\n",
                                sig);
                        break;
                }
                fprintf(stderr,
                        "emc: editor died (signal %d), restarting; unsaved "
                        "text is in the recovery directory\n",
                        sig);
                fflush(stderr);
        }
        unlink(sockpath);
        _exit(0);
        return 0;
}

/* bind the socket, fork into the background. returns 1 in the daemon
 * (child), exits in the parent, 0 on error (message on stderr). */
int daemon_start(void) {
        struct sockaddr_un a;
        mode_t old;
        pid_t pid;
        int fd, lg;
        char lp[128];

        if (!dir_ok(1) || !sock_addr(&a)) {
                fprintf(stderr,
                        "emc: bad socket dir/path %s (EMC_SOCKET to change)\n",
                        sock_path());
                return 0;
        }
        unlink(a.sun_path); /* stale: connect() failed before */
        fd  = socket(AF_UNIX, SOCK_STREAM, 0);
        old = umask(077);
        if (fd < 0 || bind(fd, (struct sockaddr*)&a, sizeof a) < 0 ||
            listen(fd, 4) < 0) {
                umask(old);
                fprintf(stderr, "emc: cannot listen on %s: %s\n", a.sun_path,
                        strerror(errno));
                return 0;
        }
        umask(old);
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        pid = fork();
        if (pid < 0) {
                fprintf(stderr, "emc: fork failed\n");
                return 0;
        }
        if (pid > 0) {
                printf("emc: daemon started (pid %d, %s)\n", (int)pid,
                       a.sun_path);
                fflush(stdout);
                _exit(0); /* socket is already listening */
        }
        setsid();
        snprintf(lp, sizeof lp, "%s.log", a.sun_path);
        lg = open(lp, O_WRONLY | O_CREAT | O_APPEND, 0600);
        close(0);
        open("/dev/null", O_RDONLY);
        if (lg >= 0) {
                dup2(lg, 1);
                dup2(lg, 2);
                if (lg > 2) close(lg);
        }
        supervise(a.sun_path); /* returns only in the editor process */
        listen_fd   = fd;
        daemon_mode = 1;
        tin = tout = -1;
        crash_handlers();
        signal(SIGHUP, SIG_IGN);
        signal(SIGTERM, on_dsig);
        signal(SIGINT, on_dsig);
        atexit(daemon_exit);
        return 1;
}

/* the screen is as big as the smallest attached client */
static void recalc_size(void) {
        int i, r = 0, c = 0;
        for (i = 0; i < nclients; i++) {
                if (clients[i].rows < 4 || clients[i].cols < 1) continue;
                if (!r || clients[i].rows < r) r = clients[i].rows;
                if (!c || clients[i].cols < c) c = clients[i].cols;
        }
        if (r) {
                sr = r;
                sc = c;
        }
        clear_all   = 1; /* bigger clients still show the old area */
        need_redraw = 1;
}

void detach_fd(int fd) {
        int i;
        for (i = 0; i < nclients; i++)
                if (clients[i].fd == fd) {
                        close(fd);
                        memmove(&clients[i], &clients[i + 1],
                                sizeof(Client) * (size_t)(nclients - i - 1));
                        nclients--;
                        break;
                }
        if (tin == fd) tin = nclients ? clients[nclients - 1].fd : -1;
        recalc_size();
}

/* detach the client the last key came from */
void detach_client(void) {
        if (tin >= 0) detach_fd(tin);
}

void client_resize(int fd, int nrw, int ncl) {
        int i;
        for (i = 0; i < nclients; i++)
                if (clients[i].fd == fd) {
                        clients[i].rows = nrw;
                        clients[i].cols = ncl;
                }
        recalc_size();
}

/* write to one client; a client that does not read for a second is dropped
 * so it cannot freeze the editor for the others. returns 0, -1 = dropped */
static int wr_client(int fd, const char* b, int n) {
        struct pollfd p;
        int r;
        while (n > 0) {
                r = (int)write(fd, b, (size_t)n);
                if (r < 0) {
                        if (errno == EINTR) continue;
                        if (errno != EAGAIN) return -1;
                        p.fd      = fd;
                        p.events  = POLLOUT;
                        p.revents = 0;
                        if (poll(&p, 1, 1000) <= 0) return -1;
                        continue;
                }
                b += r;
                n -= r;
        }
        return 0;
}

int bcast(const char* b, int n) {
        int i, lost = 0, fd;
        for (i = nclients - 1; i >= 0; i--) {
                fd = clients[i].fd;
                if (wr_client(fd, b, n) < 0) {
                        detach_fd(fd);
                        lost++;
                }
        }
        return lost;
}

static int rd_n(int fd, char* b, int n) {
        struct pollfd p;
        int r;
        while (n > 0) {
                p.fd      = fd;
                p.events  = POLLIN;
                p.revents = 0;
                if (poll(&p, 1, 1000) <= 0) return 0;
                r = (int)read(fd, b, (size_t)n);
                if (r <= 0) return 0;
                b += r;
                n -= r;
        }
        return 1;
}

/* handshake: 4-byte length, then NUL-separated: nrw ncl cwd file... */
void srv_accept(void) {
        unsigned char lb[4];
        char *p, *q, *end;
        long len;
        int fd, nrw, ncl;

        fd = accept(listen_fd, NULL, NULL);
        if (fd < 0) return;
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        if (!rd_n(fd, (char*)lb, 4)) {
                close(fd);
                return;
        }
        len = ((long)lb[0] << 24) | ((long)lb[1] << 16) | ((long)lb[2] << 8) |
              lb[3];
        if (len < 6 || len > 65536) {
                close(fd);
                return;
        }
        p = (char*)xrealloc(NULL, (size_t)len + 1);
        if (!rd_n(fd, p, (int)len)) {
                free(p);
                close(fd);
                return;
        }
        p[len] = 0;
        end    = p + len;
        nrw    = atoi(p);
        q      = p + strlen(p) + 1;
        ncl    = q < end ? atoi(q) : 0;
        q += q < end ? strlen(q) + 1 : 0;
        q += q < end ? strlen(q) + 1 : 0; /* cwd: paths are absolute already */
        if (nclients >= MAXCLI) { /* full: tell it, do not drop another */
                wr_all(fd, "emc: too many clients\r\n", 23);
                close(fd);
                free(p);
                return;
        }
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        clients[nclients].fd   = fd;
        clients[nclients].rows = nrw;
        clients[nclients].cols = ncl;
        nclients++;
        tin = fd;
        recalc_size();
        if (prompting)
                setmsg("(finish the prompt first)");
        else {
                for (; q < end; q += strlen(q) + 1)
                        if (q[0]) ed_find_file(q);
        }
        need_redraw = 1;
        refresh();
        free(p);
}

/* ---------- client ---------- */

static volatile int winch;

static void on_winch(int s) {
        (void)s;
        winch = 1;
}

static void send_size(int fd) {
        struct winsize w;
        char t[64];
        if (ioctl(1, TIOCGWINSZ, &w) != 0 || w.ws_row < 4 || w.ws_col < 1)
                return;
        snprintf(t, sizeof t, "\x1b[8;%d;%dt", w.ws_row, w.ws_col);
        wr_all(fd, t, (int)strlen(t));
}

int client_main(int fd, int nf, char** files) {
        struct winsize w;
        struct pollfd p[2];
        Buf h;
        char cwd[MAXPATH], t[MAXPATH + 8], buf[4096];
        int i, n, len;

        if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "/");
        if (ioctl(1, TIOCGWINSZ, &w) != 0 || w.ws_row < 4) {
                w.ws_row = 24;
                w.ws_col = 80;
        }
        h.b = NULL;
        h.n = h.cap = 0;
        bput(&h, "\0\0\0\0", 4);
        snprintf(t, sizeof t, "%d", w.ws_row);
        bput(&h, t, (int)strlen(t) + 1);
        snprintf(t, sizeof t, "%d", w.ws_col);
        bput(&h, t, (int)strlen(t) + 1);
        bput(&h, cwd, (int)strlen(cwd) + 1);
        for (i = 0; i < nf; i++) {
                if (files[i][0] == '/' || files[i][0] == '~')
                        snprintf(t, sizeof t, "%s", files[i]);
                else
                        snprintf(t, sizeof t, "%s/%s", cwd, files[i]);
                bput(&h, t, (int)strlen(t) + 1);
        }
        len    = h.n - 4;
        h.b[0] = (char)(len >> 24);
        h.b[1] = (char)(len >> 16);
        h.b[2] = (char)(len >> 8);
        h.b[3] = (char)len;
        raw_on();
        if (wr_all(fd, h.b, h.n) < 0) {
                raw_off();
                fprintf(stderr, "emc: daemon went away\n");
                return 1;
        }
        free(h.b);
        signal(SIGWINCH, on_winch);
        for (;;) {
                p[0].fd      = 0;
                p[0].events  = POLLIN;
                p[0].revents = 0;
                p[1].fd      = fd;
                p[1].events  = POLLIN;
                p[1].revents = 0;
                n            = poll(p, 2, -1);
                if (winch) {
                        winch = 0;
                        send_size(fd);
                }
                if (n < 0) {
                        if (errno == EINTR) continue;
                        break;
                }
                if (p[0].revents & (POLLIN | POLLHUP)) {
                        n = (int)read(0, buf, sizeof buf);
                        if (n > 0) {
                                if (wr_all(fd, buf, n) < 0) break;
                        } else if (p[0].revents & POLLHUP)
                                break;
                }
                if (p[1].revents & (POLLIN | POLLHUP)) {
                        n = (int)read(fd, buf, sizeof buf);
                        if (n <= 0) break;
                        if (wr_all(1, buf, n) < 0) break;
                }
        }
        raw_off();
        close(fd);
        printf("[detached from emc daemon]\n");
        return 0;
}
