/* proc_test.c - ed_proc_* with real child processes:  make test */
#include <sys/time.h>
#include <sys/wait.h>

#include "../src/core.h"

static int fails, checks;
#define CHECK(c)                                                            \
        do {                                                                \
                checks++;                                                   \
                if (!(c)) {                                                 \
                        fails++;                                            \
                        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
                }                                                           \
        } while (0)

typedef struct {
        char* out;
        long n;
        int done, status, calls, pid;
} Res;

static double now(void) {
        struct timeval t;
        gettimeofday(&t, NULL);
        return (double)t.tv_sec + (double)t.tv_usec / 1e6;
}

static void on_data(EdProc* p, const char* b, int n) {
        Res* r = (Res*)ed_proc_user(p);
        r->out = (char*)realloc(r->out, (size_t)(r->n + n + 1));
        memcpy(r->out + r->n, b, (size_t)n);
        r->n += n;
        r->out[r->n] = 0;
        r->calls++;
}

static void on_exit_cb(EdProc* p, int st) {
        Res* r    = (Res*)ed_proc_user(p);
        r->done   = 1;
        r->status = st;
}

static EdProc* start(Res* r, const char* const argv[], EdProcOpts* o) {
        memset(r, 0, sizeof *r);
        o->on_data = on_data;
        o->on_exit = on_exit_cb;
        o->user    = r;
        return ed_proc_start(argv, o);
}

static int wait_done(Res* r, double secs) {
        double t0 = now();
        while (!r->done && now() - t0 < secs) pump();
        return r->done;
}

/* alive = exists and is not a zombie (an orphan nobody reaps stays a zombie) */
static int alive(int pid) {
        char path[64], buf[256], *rp;
        FILE* f;
        sprintf(path, "/proc/%d/stat", pid);
        f = fopen(path, "r");
        if (!f) return 0;
        buf[0] = 0;
        if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
        fclose(f);
        rp = strrchr(buf, ')');
        return rp && rp[2] != 'Z';
}

static int exit_code(int st) { return WIFEXITED(st) ? WEXITSTATUS(st) : -1; }

static void test_basic(void) {
        Res r;
        EdProcOpts o;
        const char* a1[] = {"sh", "-c", "printf 'h\xC3\xA9llo\\n'; exit 3",
                            NULL};
        const char* a2[] = {"cat", NULL};
        const char* a3[] = {"sh", "-c", "echo out; echo err 1>&2", NULL};
        const char* a4[] = {"pwd", NULL};
        const char* a5[] = {"/nonexistent/prog", NULL};
        const char* a6[] = {"sh", "-c", "read x; echo got:$x", NULL};
        EdProc* p;
        char* big;
        long i;

        memset(&o, 0, sizeof o);
        p = start(&r, a1, &o);
        CHECK(p != NULL && ed_proc_pid(p) > 0);
        CHECK(wait_done(&r, 5));
        CHECK(r.out && !strcmp(r.out, "h\xC3\xA9llo\n") &&
              exit_code(r.status) == 3);
        free(r.out);

        memset(&o, 0, sizeof o);
        o.stdin_pipe = 1;
        p            = start(&r, a2, &o);
        CHECK(ed_proc_write(p, "abc", 3) == 1);
        CHECK(ed_proc_write(p, "def\n", 4) == 1);
        ed_proc_close_stdin(p);
        CHECK(wait_done(&r, 5));
        CHECK(r.out && !strcmp(r.out, "abcdef\n") && exit_code(r.status) == 0);
        free(r.out);

        memset(&o, 0,
               sizeof o); /* no stdin pipe: write refused, stdin is /dev/null */
        p = start(&r, a2, &o);
        CHECK(ed_proc_write(p, "x", 1) == 0);
        CHECK(wait_done(&r, 5) && r.n == 0);
        free(r.out);

        memset(&o, 0, sizeof o);
        p = start(&r, a3, &o);
        CHECK(wait_done(&r, 5) && r.out &&
              !strcmp(r.out, "out\n")); /* stderr dropped */
        free(r.out);
        memset(&o, 0, sizeof o);
        o.merge_stderr = 1;
        p              = start(&r, a3, &o);
        CHECK(wait_done(&r, 5) && r.out && strstr(r.out, "out\n") &&
              strstr(r.out, "err\n"));
        free(r.out);

        memset(&o, 0, sizeof o);
        o.cwd = "/tmp";
        p     = start(&r, a4, &o);
        CHECK(wait_done(&r, 5) && r.out && !strcmp(r.out, "/tmp\n"));
        free(r.out);

        memset(&o, 0, sizeof o);
        p = start(&r, a5, &o);
        CHECK(p != NULL && wait_done(&r, 5) && exit_code(r.status) == 127);
        free(r.out);

        memset(&o, 0, sizeof o);
        o.stdin_pipe = 1; /* a reply that depends on input */
        p            = start(&r, a6, &o);
        ed_proc_write(p, "42\n", 3);
        CHECK(wait_done(&r, 5) && r.out && !strcmp(r.out, "got:42\n"));
        free(r.out);

        /* 3 MB through cat: the queued writes never block the editor and
         * nothing is lost */
        big = (char*)malloc(3L * 1024 * 1024);
        for (i = 0; i < 3L * 1024 * 1024; i++) big[i] = (char)('a' + i % 26);
        memset(&o, 0, sizeof o);
        o.stdin_pipe = 1;
        p            = start(&r, a2, &o);
        ed_proc_write(p, big, 3 * 1024 * 1024);
        ed_proc_close_stdin(p);
        CHECK(wait_done(&r, 20));
        CHECK(r.n == 3L * 1024 * 1024 && !memcmp(r.out, big, (size_t)r.n));
        free(r.out);
        free(big);

        /* argv NULL / empty */
        CHECK(ed_proc_start(NULL, &o) == NULL);
}

static void test_limits(void) {
        Res r;
        EdProcOpts o;
        const char* sl[]  = {"sleep", "30", NULL};
        const char* yes[] = {"yes", NULL};
        const char* grp[] = {"sh", "-c", "sleep 30 & echo $! ; wait", NULL};
        const char* ign[] = {"sh", "-c", "trap '' TERM; sleep 30", NULL};
        EdProc* p;
        double t0;
        int pid, k;

        memset(&o, 0, sizeof o);
        o.timeout_ms = 300;
        t0           = now();
        p            = start(&r, sl, &o);
        CHECK(wait_done(&r, 5));
        CHECK(now() - t0 < 3.0 && WIFSIGNALED(r.status)); /* timeout: SIGTERM */
        free(r.out);

        memset(&o, 0, sizeof o);
        o.timeout_ms = 300; /* ignores SIGTERM: SIGKILL after the grace */
        t0           = now();
        p            = start(&r, ign, &o);
        CHECK(wait_done(&r, 8));
        CHECK(now() - t0 < 4.0 && WIFSIGNALED(r.status) &&
              WTERMSIG(r.status) == SIGKILL);
        free(r.out);

        memset(&o, 0, sizeof o);
        o.max_output = 100000; /* endless output */
        p            = start(&r, yes, &o);
        CHECK(wait_done(&r, 10));
        CHECK(r.n == 100000 && WIFSIGNALED(r.status));
        free(r.out);

        memset(&o, 0, sizeof o);
        p = start(&r, sl, &o);
        for (k = 0; k < 5; k++) pump();
        ed_proc_stop(p);
        t0 = now();
        CHECK(wait_done(&r, 5) && now() - t0 < 3.0);
        free(r.out);

        /* the whole group dies, not only the shell */
        memset(&o, 0, sizeof o);
        p  = start(&r, grp, &o);
        t0 = now();
        while (!r.out && now() - t0 < 5)
                pump(); /* it printed the pid of its child */
        pid = r.out ? atoi(r.out) : 0;
        CHECK(pid > 1 && alive(pid));
        ed_proc_stop(p);
        CHECK(wait_done(&r, 5));
        for (k = 0; k < 50 && alive(pid); k++) usleep(20000);
        CHECK(!alive(pid)); /* the sleep was in the group: gone too */
        free(r.out);

        /* stop_all */
        {
                Res r1, r2;
                EdProc *a, *b;
                memset(&o, 0, sizeof o);
                a = start(&r1, sl, &o);
                b = start(&r2, sl, &o);
                (void)a;
                (void)b;
                ed_proc_stop_all();
                CHECK(wait_done(&r1, 5) && wait_done(&r2, 5));
                free(r1.out);
                free(r2.out);
        }
        CHECK(!proc_active());
}

static Res chain_r;

static void chain_exit(EdProc* p, int st) {
        EdProcOpts o;
        const char* a[] = {"echo", "second", NULL};
        (void)p;
        (void)st;
        memset(&o, 0, sizeof o);
        o.on_data = on_data;
        o.on_exit = on_exit_cb;
        o.user    = &chain_r;
        ed_proc_start(a, &o); /* start another from a callback */
}

static void test_reentrant(void) {
        Res r;
        EdProcOpts o;
        const char* a[] = {"true", NULL};
        memset(&chain_r, 0, sizeof chain_r);
        memset(&r, 0, sizeof r);
        memset(&o, 0, sizeof o);
        o.on_exit = chain_exit;
        ed_proc_start(a, &o);
        CHECK(wait_done(&chain_r, 5) && chain_r.out &&
              !strcmp(chain_r.out, "second\n"));
        free(chain_r.out);
}

int main(void) {
        buf_new("*scratch*");
        buf_load(0);
        tin = -1;
        signal(SIGPIPE, SIG_IGN);
        test_basic();
        test_limits();
        test_reentrant();
        printf("%d proc checks, %d failed\n", checks, fails);
        return fails != 0;
}
