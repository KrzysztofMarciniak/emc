/* daemon.c - emc --daemon: the editor keeps running without a terminal and
 * listens on a unix socket. plain `emc [files]` connects to it as a thin
 * client: its keys go to the daemon, the daemon's screen output comes back.
 * one client at a time; a new one takes over. C-x C-c only detaches. */
#include "core.h"

static char spath[108];

static const char *sock_path(void)
{
    const char *e = getenv("EMC_SOCKET"), *x;
    if (spath[0]) return spath;
    if (e && e[0]) snprintf(spath, sizeof spath, "%s", e);
    else if ((x = getenv("XDG_RUNTIME_DIR")) != NULL && x[0])
        snprintf(spath, sizeof spath, "%s/emc.sock", x);
    else snprintf(spath, sizeof spath, "/tmp/emc-%lu/sock", (unsigned long)getuid());
    return spath;
}

/* the socket's directory must be ours (and private under /tmp) */
static int dir_ok(int create)
{
    char d[108], *sl;
    struct stat st;
    snprintf(d, sizeof d, "%s", sock_path());
    sl = strrchr(d, '/');
    if (!sl || sl == d) return 1;
    *sl = 0;
    if (create && mkdir(d, 0700) < 0 && errno != EEXIST) return 0;
    if (lstat(d, &st) < 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid()) return 0;
    if (!strncmp(d, "/tmp/emc-", 9) && (st.st_mode & 077)) return 0;
    return 1;
}

int wr_all(int fd, const char *b, int n)
{
    int r;
    while (n > 0) {
        r = (int)write(fd, b, (size_t)n);
        if (r < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN) { usleep(1000); continue; }
            return -1;
        }
        b += r;
        n -= r;
    }
    return 0;
}

static int sock_addr(struct sockaddr_un *a)
{
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    if (strlen(sock_path()) >= sizeof a->sun_path) return 0;
    strcpy(a->sun_path, sock_path());
    return 1;
}

/* fd of a live daemon, or -1 */
int sock_connect(void)
{
    struct sockaddr_un a;
    int fd;
    if (!dir_ok(0) || !sock_addr(&a)) return -1;
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { close(fd); return -1; }
    return fd;
}

/* ---------- server ---------- */

void daemon_exit(void)
{
    if (daemon_mode) unlink(sock_path());
}

static void on_dsig(int s)
{
    (void)s;
    unlink(spath);
    _exit(1);
}

/* bind the socket, fork into the background. returns 1 in the daemon
 * (child), exits in the parent, 0 on error (message on stderr). */
int daemon_start(void)
{
    struct sockaddr_un a;
    mode_t old;
    pid_t pid;
    int fd, lg;
    char lp[128];

    if (!dir_ok(1) || !sock_addr(&a)) {
        fprintf(stderr, "emc: bad socket dir/path %s (EMC_SOCKET to change)\n", sock_path());
        return 0;
    }
    unlink(a.sun_path);                 /* stale: connect() failed before */
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    old = umask(077);
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) < 0 || listen(fd, 4) < 0) {
        umask(old);
        fprintf(stderr, "emc: cannot listen on %s: %s\n", a.sun_path, strerror(errno));
        return 0;
    }
    umask(old);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    pid = fork();
    if (pid < 0) { fprintf(stderr, "emc: fork failed\n"); return 0; }
    if (pid > 0) {
        printf("emc: daemon started (pid %d, %s)\n", (int)pid, a.sun_path);
        fflush(stdout);
        _exit(0);                       /* socket is already listening */
    }
    setsid();
    snprintf(lp, sizeof lp, "%s.log", a.sun_path);
    lg = open(lp, O_WRONLY | O_CREAT | O_APPEND, 0600);
    close(0);
    open("/dev/null", O_RDONLY);
    if (lg >= 0) { dup2(lg, 1); dup2(lg, 2); if (lg > 2) close(lg); }
    listen_fd = fd;
    daemon_mode = 1;
    tin = tout = -1;
    signal(SIGHUP, SIG_IGN);
    signal(SIGTERM, on_dsig);
    signal(SIGINT, on_dsig);
    signal(SIGSEGV, on_dsig);
    atexit(daemon_exit);
    return 1;
}

void detach_client(void)
{
    if (client_fd >= 0) close(client_fd);
    client_fd = tin = tout = -1;
}

static int rd_n(int fd, char *b, int n)
{
    struct pollfd p;
    int r;
    while (n > 0) {
        p.fd = fd; p.events = POLLIN; p.revents = 0;
        if (poll(&p, 1, 1000) <= 0) return 0;
        r = (int)read(fd, b, (size_t)n);
        if (r <= 0) return 0;
        b += r;
        n -= r;
    }
    return 1;
}

/* handshake: 4-byte length, then NUL-separated: rows cols cwd file... */
void srv_accept(void)
{
    unsigned char lb[4];
    char *p, *q, *end;
    long len;
    int fd, rows, cols;

    fd = accept(listen_fd, NULL, NULL);
    if (fd < 0) return;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (!rd_n(fd, (char *)lb, 4)) { close(fd); return; }
    len = ((long)lb[0] << 24) | ((long)lb[1] << 16) | ((long)lb[2] << 8) | lb[3];
    if (len < 6 || len > 65536) { close(fd); return; }
    p = (char *)xrealloc(NULL, (size_t)len + 1);
    if (!rd_n(fd, p, (int)len)) { free(p); close(fd); return; }
    p[len] = 0;
    end = p + len;
    rows = atoi(p);
    q = p + strlen(p) + 1;
    cols = q < end ? atoi(q) : 0;
    q += q < end ? strlen(q) + 1 : 0;
    q += q < end ? strlen(q) + 1 : 0;           /* cwd: paths are absolute already */
    detach_client();                            /* new client takes over */
    client_fd = tin = tout = fd;
    if (rows > 3 && cols > 0) { sr = rows; sc = cols; }
    if (prompting) setmsg("(finish the prompt first)");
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

static void on_winch(int s)
{
    (void)s;
    winch = 1;
}

static void send_size(int fd)
{
    struct winsize w;
    char t[64];
    if (ioctl(1, TIOCGWINSZ, &w) != 0 || w.ws_row < 4 || w.ws_col < 1) return;
    snprintf(t, sizeof t, "\x1b[8;%d;%dt", w.ws_row, w.ws_col);
    wr_all(fd, t, (int)strlen(t));
}

int client_main(int fd, int nf, char **files)
{
    struct winsize w;
    struct pollfd p[2];
    Buf h;
    char cwd[MAXPATH], t[MAXPATH + 8], buf[4096];
    int i, n, len;

    if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "/");
    if (ioctl(1, TIOCGWINSZ, &w) != 0 || w.ws_row < 4) { w.ws_row = 24; w.ws_col = 80; }
    h.b = NULL; h.n = h.cap = 0;
    bput(&h, "\0\0\0\0", 4);
    snprintf(t, sizeof t, "%d", w.ws_row); bput(&h, t, (int)strlen(t) + 1);
    snprintf(t, sizeof t, "%d", w.ws_col); bput(&h, t, (int)strlen(t) + 1);
    bput(&h, cwd, (int)strlen(cwd) + 1);
    for (i = 0; i < nf; i++) {
        if (files[i][0] == '/' || files[i][0] == '~') snprintf(t, sizeof t, "%s", files[i]);
        else snprintf(t, sizeof t, "%s/%s", cwd, files[i]);
        bput(&h, t, (int)strlen(t) + 1);
    }
    len = h.n - 4;
    h.b[0] = (char)(len >> 24); h.b[1] = (char)(len >> 16);
    h.b[2] = (char)(len >> 8); h.b[3] = (char)len;
    raw_on();
    if (wr_all(fd, h.b, h.n) < 0) {
        raw_off();
        fprintf(stderr, "emc: daemon went away\n");
        return 1;
    }
    free(h.b);
    signal(SIGWINCH, on_winch);
    for (;;) {
        p[0].fd = 0; p[0].events = POLLIN; p[0].revents = 0;
        p[1].fd = fd; p[1].events = POLLIN; p[1].revents = 0;
        n = poll(p, 2, -1);
        if (winch) { winch = 0; send_size(fd); }
        if (n < 0) { if (errno == EINTR) continue; break; }
        if (p[0].revents & (POLLIN | POLLHUP)) {
            n = (int)read(0, buf, sizeof buf);
            if (n > 0) { if (wr_all(fd, buf, n) < 0) break; }
            else if (p[0].revents & POLLHUP) break;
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
