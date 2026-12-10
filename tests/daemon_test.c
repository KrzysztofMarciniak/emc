/* daemon_test.c - many clients on one daemon, over real unix sockets, in
 * one process (no fork, no terminal, no libtcc):  make test */
#include <sys/time.h>

#include "../src/core.h"

static int fails, checks;
#define CHECK(c)                                                             \
        do {                                                                 \
                if (getenv("TRACE")) fprintf(stderr, "line %d\n", __LINE__); \
                checks++;                                                    \
                if (!(c)) {                                                  \
                        fails++;                                             \
                        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);  \
                }                                                            \
        } while (0)

static char path[108];

static int listen_on(void) {
        struct sockaddr_un a;
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        memset(&a, 0, sizeof a);
        a.sun_family = AF_UNIX;
        strcpy(a.sun_path, path);
        unlink(path);
        if (fd < 0 || bind(fd, (struct sockaddr*)&a, sizeof a) < 0 ||
            listen(fd, 32) < 0) {
                perror("listen");
                exit(2);
        }
        return fd;
}

/* what client_main sends: 4-byte length, then rows cols cwd files, NUL
 * separated */
static int attach(int nr, int nc) {
        char body[128], hdr[4];
        int n, fd = sock_connect();
        if (fd < 0) {
                printf("connect failed\n");
                exit(2);
        }
        n = sprintf(body, "%d", nr) + 1;
        n += sprintf(body + n, "%d", nc) + 1;
        n += sprintf(body + n, "/tmp") + 1;
        hdr[0] = 0;
        hdr[1] = 0;
        hdr[2] = 0;
        hdr[3] = (char)n;
        write(fd, hdr, 4);
        write(fd, body, (size_t)n);
        srv_accept();
        return fd;
}

static int drain(int fd, char* out,
                 int cap) /* what the client has been sent so far */
{
        struct pollfd p;
        int n    = 0, r;
        p.fd     = fd;
        p.events = POLLIN;
        while (n < cap - 1 && poll(&p, 1, 20) > 0 &&
               (r = (int)read(fd, out + n, (size_t)(cap - 1 - n))) > 0)
                n += r;
        out[n] = 0;
        return n;
}

static double now(void) {
        struct timeval t;
        gettimeofday(&t, NULL);
        return (double)t.tv_sec + (double)t.tv_usec / 1e6;
}

int main(void) {
        static char oa[1 << 16], ob[1 << 16];
        int a, b, c, i, k, extra[MAXCLI];
        double t0;

        snprintf(path, sizeof path, "/tmp/emc-test-%d.sock", (int)getpid());
        setenv("EMC_SOCKET", path, 1);
        buf_new("*scratch*");
        buf_load(0);
        listen_fd   = listen_on();
        daemon_mode = 1;
        tin = tout = -1;
        signal(SIGPIPE, SIG_IGN);

        /* no client: nothing to draw, no crash */
        refresh();
        CHECK(nclients == 0);

        a = attach(24, 80);
        CHECK(nclients == 1 && sr == 24 && sc == 80);
        b = attach(20, 60);
        CHECK(nclients == 2);
        CHECK(sr == 20 && sc == 60); /* the smallest client wins */

        /* both see the same frame; the first one after a size change clears the
         * screen */
        drain(a, oa, sizeof oa);
        drain(b, ob, sizeof ob); /* output of the attach itself */
        ed_insert("shared \xE6\x97\xA5");
        refresh();
        CHECK(drain(a, oa, sizeof oa) > 0 && drain(b, ob, sizeof ob) > 0);
        CHECK(!strcmp(oa, ob));
        CHECK(strstr(oa, "shared \xE6\x97\xA5") != NULL);
        refresh();
        drain(a, oa, sizeof oa);
        drain(b, ob, sizeof ob);
        CHECK(strstr(oa, "\x1b[2J") ==
              NULL); /* only cleared when the size changed */

        /* keys from either client reach the editor */
        write(a, "x", 1);
        k = pump();
        CHECK(k == 'x' && tin == clients[0].fd);
        write(b, "y", 1);
        k = pump();
        CHECK(k == 'y' && tin == clients[1].fd);

        /* a multi-byte key is read whole from one client */
        write(b, "\xC3\xA9", 2);
        k = read_key();
        CHECK(k == U(0xE9));

        /* resize from one client changes the shared size to the new minimum */
        write(b, "\x1b[8;30;100tz", 12);
        k = read_key();
        CHECK(k == 'z');
        CHECK(clients[1].rows == 30 && clients[1].cols == 100);
        CHECK(sr == 24 && sc == 80); /* a (24x80) is now the smallest */
        refresh();
        drain(a, oa, sizeof oa);
        CHECK(strstr(oa, "\x1b[2J") != NULL);

        /* a client that goes away is dropped, the others carry on */
        close(b);
        for (i = 0; i < 5 && nclients == 2; i++) pump();
        CHECK(nclients == 1);
        ed_insert("!");
        refresh();
        CHECK(drain(a, oa, sizeof oa) > 0);

        /* C-x C-c / ed_quit only detaches the client that typed it */
        b = attach(24, 80);
        CHECK(nclients == 2);
        tin = clients[1].fd;
        ed_quit();
        CHECK(nclients == 1);
        close(b);

        /* a client that never reads must not freeze the editor */
        c = attach(24, 80);
        CHECK(nclients == 2);
        drain(a, oa, sizeof oa);
        t0 = now();
        for (i = 0; i < 400 && nclients == 2; i++) {
                ed_insert("some text to change the frame ");
                refresh();
                drain(a, oa, sizeof oa); /* a keeps reading, c does not */
        }
        CHECK(nclients == 1); /* the stuck one was dropped */
        CHECK(now() - t0 < 5.0);
        close(c);
        ed_insert("still alive");
        refresh();
        CHECK(drain(a, oa, sizeof oa) > 0);

        /* limit: client number MAXCLI + 1 is refused with a message */
        for (i = 0; i < MAXCLI - 1; i++) extra[i] = attach(24, 80);
        CHECK(nclients == MAXCLI);
        c = attach(24, 80);
        CHECK(nclients == MAXCLI);
        CHECK(drain(c, ob, sizeof ob) > 0 &&
              strstr(ob, "too many clients") != NULL);
        close(c);
        for (i = 0; i < MAXCLI - 1; i++) close(extra[i]);
        for (i = 0; i < 40 && nclients > 1; i++) pump();
        CHECK(nclients == 1);

        /* last client leaves: no client, no output, the editor state is kept */
        close(a);
        for (i = 0; i < 5 && nclients; i++) pump();
        CHECK(nclients == 0 && tin == -1);
        refresh();
        CHECK(CB->nrows >= 1);

        unlink(path);
        printf("%d daemon checks, %d failed\n", checks, fails);
        return fails != 0;
}
