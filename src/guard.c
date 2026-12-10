/* guard.c - script code cannot take the editor down.
 *
 * every call into a script (key binding, command, watch/idle callback, job
 * done, process callback, completion generator, init) goes through a guard
 * that sets a recovery point. if the script crashes (SIGSEGV, SIGBUS, SIGFPE,
 * SIGILL, SIGABRT) or hangs for more than 5 s without ever coming back to the
 * event loop (watchdog thread), the signal handler jumps back to the guard:
 * the editor reports it, repairs every buffer's invariants, and goes on. a
 * script that fails 3 times is disabled: its bindings, commands, watches,
 * idles and child processes are removed until it is loaded again.
 *
 * caveat: the JIT code shares the editor's heap. a script that corrupts memory
 * can still bring the process down; the crash dump (recover.c) covers that. */
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>

#include "core.h"

#define MAXSCRIPT 64
#define STRIKES 3
#define HANG_MS 5000

typedef struct {
        char name[64];
        int crashes, disabled;
} Script;

static Script tab[MAXSCRIPT];
static int nscripts;

int cur_owner; /* script whose code is running, 0 = core */
static sigjmp_buf* jmp;
static volatile int depth;
static volatile sig_atomic_t last_sig;
static volatile long t_enter,
    t_beat; /* ms: guard entered, last pass through the event loop */
static pthread_t editor_thread;
static int watchdog_started;

/* ---- script table ---- */

int owner_register(const char* path) {
        const char* base = strrchr(path, '/');
        int i;
        base = base ? base + 1 : path;
        for (i = 0; i < nscripts; i++)
                if (!strcmp(tab[i].name, base)) {
                        tab[i].crashes = tab[i].disabled = 0;
                        return i + 1;
                }
        if (nscripts >= MAXSCRIPT) return 0;
        snprintf(tab[nscripts].name, sizeof tab[nscripts].name, "%s", base);
        tab[nscripts].crashes = tab[nscripts].disabled = 0;
        return ++nscripts;
}

static const char* owner_name(int o) {
        return (o > 0 && o <= nscripts) ? tab[o - 1].name : "core";
}

static void owner_disable(int o) {
        int i, t;
        if (o <= 0 || o > nscripts) return;
        tab[o - 1].disabled = 1;
        for (i = 0, t = 0; i < nbinds; i++)
                if (binds[i].owner != o) binds[t++] = binds[i];
        nbinds = t;
        for (i = 0, t = 0; i < nbb; i++)
                if (bbinds[i].owner != o) bbinds[t++] = bbinds[i];
        nbb = t;
        for (i = 0, t = 0; i < ncmds; i++)
                if (cmds[i].owner != o) cmds[t++] = cmds[i];
        ncmds = t;
        for (i = 0, t = 0; i < nidle; i++)
                if (idles[i].owner != o) idles[t++] = idles[i];
        nidle = t;
        for (i = nwatch - 1; i >= 0; i--)
                if (watches[i].owner == o) ed_unwatch(watches[i].fd);
        proc_stop_owner(o);
}

/* every registration a script made: used when the whole configuration is
 * reloaded */
void owners_clear_all(void) {
        int i, t;
        for (i = 0, t = 0; i < nbinds; i++)
                if (binds[i].owner == 0) binds[t++] = binds[i];
        nbinds = t;
        for (i = 0, t = 0; i < nbb; i++)
                if (bbinds[i].owner == 0) bbinds[t++] = bbinds[i];
        nbb = t;
        for (i = 0, t = 0; i < ncmds; i++)
                if (cmds[i].owner == 0) cmds[t++] = cmds[i];
        ncmds = t;
        for (i = 0, t = 0; i < nidle; i++)
                if (idles[i].owner == 0) idles[t++] = idles[i];
        nidle = t;
        for (i = nwatch - 1; i >= 0; i--)
                if (watches[i].owner != 0) ed_unwatch(watches[i].fd);
}

/* ---- repair after a crash or an interrupted script ---- */

static void repair(Buffer* b) {
        int i;
        if (!b->rows || b->nrows < 1) {
                b->rows      = (Row*)xrealloc(b->rows, sizeof(Row));
                b->rows[0].s = sdup("", 0);
                b->rows[0].n = 0;
                b->nrows     = 1;
        }
        for (i = 0; i < b->nrows; i++) {
                if (!b->rows[i].s) {
                        b->rows[i].s = sdup("", 0);
                        b->rows[i].n = 0;
                } else if (b->rows[i].n < 0 ||
                           memchr(b->rows[i].s, 0, (size_t)b->rows[i].n))
                        b->rows[i].n = (int)strlen(b->rows[i].s);
        }
        if (b->cy < 0) b->cy = 0;
        if (b->cy >= b->nrows) b->cy = b->nrows - 1;
        if (b->cx < 0) b->cx = 0;
        if (b->cx > b->rows[b->cy].n) b->cx = b->rows[b->cy].n;
        b->cx = u8_snap(b->rows[b->cy].s, b->rows[b->cy].n, b->cx);
}

void buffers_repair(void) {
        int i;
        for (i = 0; i < nbufs; i++) repair(bufs[i]);
        if (curbuf >= 0 && mky >= CB->nrows) mky = -1;
        need_redraw = 1;
}

/* ---- the guard ---- */

static void crashed(int owner, int sig) {
        char m[160];
        const char* why = sig == SIGALRM   ? "hung"
                          : sig == SIGSEGV ? "crashed (SIGSEGV)"
                          : sig == SIGBUS  ? "crashed (SIGBUS)"
                          : sig == SIGFPE  ? "crashed (SIGFPE)"
                          : sig == SIGABRT ? "aborted"
                                           : "crashed";
        buffers_repair();
        if (owner > 0 && owner <= nscripts &&
            ++tab[owner - 1].crashes >= STRIKES) {
                owner_disable(owner);
                snprintf(m, sizeof m,
                         "%s %s; disabled after %d failures (load it again to "
                         "retry)",
                         owner_name(owner), why, STRIKES);
        } else {
                snprintf(m, sizeof m, "%s %s", owner_name(owner), why);
        }
        setmsg(m);
}

static void* watchdog(void* unused) {
        long t, last;
        (void)unused;
        for (;;) {
                sleep(1);
                if (depth <= 0) continue;
                t    = mono_ms();
                last = t_enter > t_beat ? t_enter : t_beat;
                if (t - last < HANG_MS) continue;
                recover_emergency(); /* the text is safe on disk before we
                                        interrupt */
                pthread_kill(editor_thread, SIGALRM);
                t_enter = t_beat = mono_ms(); /* give it the same time again
                                                 before the next try */
        }
        return NULL;
}

/* the event loop is alive: a script waiting for a key is not hung */
void guard_beat(void) { t_beat = mono_ms(); }

int guard_active(void) { return jmp != NULL; }

void guard_jump(int sig) {
        last_sig = sig;
        siglongjmp(*jmp, 1);
}

/* run thunk(ctx) as code of the script `owner`. 0 = it ran, -1 = it crashed,
 * hung, or the script is disabled */
static int guard_run(int owner, void (*thunk)(void*), void* ctx) {
        sigjmp_buf here, *prev = jmp;
        int prev_owner = cur_owner;

        if (owner > 0 && owner <= nscripts && tab[owner - 1].disabled)
                return -1;
        if (!watchdog_started) {
                pthread_t t;
                pthread_attr_t a;
                editor_thread = pthread_self();
                pthread_attr_init(&a);
                pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
                if (pthread_create(&t, &a, watchdog, NULL) == 0)
                        watchdog_started = 1;
                pthread_attr_destroy(&a);
        }
        if (sigsetjmp(here, 1)) { /* a fatal signal came back to us */
                jmp       = prev;
                cur_owner = prev_owner;
                depth--;
                crashed(owner, last_sig);
                return -1;
        }
        jmp       = &here;
        cur_owner = owner;
        if (depth++ == 0) t_enter = mono_ms();
        thunk(ctx);
        depth--;
        jmp       = prev;
        cur_owner = prev_owner;
        return 0;
}

/* one wrapper per callback shape */
typedef struct {
        void (*v)(void);
        void (*i)(int);
        void (*p)(void*);
        void (*pi)(void*, int);
        void (*data)(EdProc*, const char*, int);
        void (*exit)(EdProc*, int);
        void (*gen)(const char*, void (*)(const char*));
        void (*add)(const char*);
        void* a;
        EdProc* proc;
        const char* s;
        int n;
} Call;

static void t_v(void* c) { ((Call*)c)->v(); }

static void t_i(void* c) { ((Call*)c)->i(((Call*)c)->n); }

static void t_p(void* c) { ((Call*)c)->p(((Call*)c)->a); }

static void t_pi(void* c) { ((Call*)c)->pi(((Call*)c)->a, ((Call*)c)->n); }

static void t_data(void* c) {
        ((Call*)c)->data(((Call*)c)->proc, ((Call*)c)->s, ((Call*)c)->n);
}

static void t_exit(void* c) {
        ((Call*)c)->exit(((Call*)c)->proc, ((Call*)c)->n);
}

static void t_gen(void* c) { ((Call*)c)->gen(((Call*)c)->s, ((Call*)c)->add); }

int guard_v(int owner, void (*fn)(void)) {
        Call c;
        memset(&c, 0, sizeof c);
        c.v = fn;
        return guard_run(owner, t_v, &c);
}

int guard_i(int owner, void (*fn)(int), int n) {
        Call c;
        memset(&c, 0, sizeof c);
        c.i = fn;
        c.n = n;
        return guard_run(owner, t_i, &c);
}

int guard_p(int owner, void (*fn)(void*), void* a) {
        Call c;
        memset(&c, 0, sizeof c);
        c.p = fn;
        c.a = a;
        return guard_run(owner, t_p, &c);
}

int guard_pi(int owner, void (*fn)(void*, int), void* a, int n) {
        Call c;
        memset(&c, 0, sizeof c);
        c.pi = fn;
        c.a  = a;
        c.n  = n;
        return guard_run(owner, t_pi, &c);
}

int guard_data(int owner, void (*fn)(EdProc*, const char*, int), EdProc* p,
               const char* b, int n) {
        Call c;
        memset(&c, 0, sizeof c);
        c.data = fn;
        c.proc = p;
        c.s    = b;
        c.n    = n;
        return guard_run(owner, t_data, &c);
}

int guard_exit(int owner, void (*fn)(EdProc*, int), EdProc* p, int st) {
        Call c;
        memset(&c, 0, sizeof c);
        c.exit = fn;
        c.proc = p;
        c.n    = st;
        return guard_run(owner, t_exit, &c);
}

int guard_gen(int owner, void (*gen)(const char*, void (*)(const char*)),
              const char* text, void (*add)(const char*)) {
        Call c;
        memset(&c, 0, sizeof c);
        c.gen = gen;
        c.s   = text;
        c.add = add;
        return guard_run(owner, t_gen, &c);
}
