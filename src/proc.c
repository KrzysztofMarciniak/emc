/* proc.c - child processes for scripts (ed_proc_*). one list, one reader,
 * one tick: reads are driven by the editor's poll loop through ed_watch,
 * everything else (queued writes, timeouts, kill escalation, reaping) by
 * proc_tick(), which pump() calls every round. */
#include <sys/wait.h>
#include <time.h>

#include "core.h"

#define DEF_OUTPUT (8L * 1024 * 1024)
#define KILL_GRACE 1000

struct EdProc {
        int pid, rfd, wfd, status, reaped, eof, close_wr, stopping;
        long total;
        long t_start, t_kill; /* ms, monotonic; t_kill 0 = no kill scheduled */
        Buf wq;
        int wpos;
        EdProcOpts o;
        int owner, epoch;
        EdProc* next;
};

static EdProc* procs;
static int exit_hook, epoch_now;

/* the editor ends: its children (own process groups) go with it */
static void kill_children(void) {
        EdProc* p;
        for (p = procs; p; p = p->next)
                if (!p->reaped && p->pid > 0) kill(-p->pid, SIGTERM);
}

#define now_ms mono_ms

static void close_wfd(EdProc* p) {
        if (p->wfd >= 0) {
                close(p->wfd);
                p->wfd = -1;
        }
}

static void unlink_proc(EdProc* p) {
        EdProc** q;
        for (q = &procs; *q; q = &(*q)->next)
                if (*q == p) {
                        *q = p->next;
                        break;
                }
}

static void signal_group(EdProc* p, int sig) {
        if (p->pid > 0 && !p->reaped) kill(-p->pid, sig);
}

static void begin_stop(EdProc* p) {
        if (p->stopping) return;
        p->stopping = 1;
        signal_group(p, SIGTERM);
        p->t_kill = now_ms() + KILL_GRACE;
}

/* the read side: called by the poll loop when the pipe has data or hung up */
static void proc_read(int fd) {
        EdProc* p;
        char b[4097];
        int n;
        long cap;

        for (p = procs; p; p = p->next)
                if (p->rfd == fd) break;
        if (!p) {
                ed_unwatch(fd);
                return;
        }
        cap = p->o.max_output > 0   ? p->o.max_output
              : p->o.max_output < 0 ? 0x7fffffffffffffffL
                                    : DEF_OUTPUT;
        for (;;) {
                n = (int)read(fd, b, 4096);
                if (n > 0) {
                        if (p->stopping && p->total >= cap)
                                continue; /* over the cap: drain, drop */
                        p->total += n;
                        if (p->total > cap) {
                                n -= (int)(p->total - cap);
                                p->total = cap;
                                begin_stop(p);
                        }
                        if (n > 0 && p->o.on_data) {
                                b[n] = 0;
                                guard_data(p->owner, p->o.on_data, p, b, n);
                        }
                        /* the callback may have stopped or finished us */
                        for (p = procs; p; p = p->next)
                                if (p->rfd == fd) break;
                        if (!p) return;
                        continue;
                }
                if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
                        ed_unwatch(fd);
                        close(fd);
                        p->rfd = -1;
                        p->eof = 1;
                }
                return;
        }
}

/* finish a process whose output ended and that was reaped */
static void finish(EdProc* p) {
        void (*cb)(EdProc*, int) = p->o.on_exit;
        int st                   = p->status;
        unlink_proc(p);
        close_wfd(p);
        if (p->rfd >= 0) {
                ed_unwatch(p->rfd);
                close(p->rfd);
        }
        if (cb) guard_exit(p->owner, cb, p, st);
        free(p->wq.b);
        free(p);
}

static void flush_writes(EdProc* p) {
        int r;
        while (p->wfd >= 0 && p->wpos < p->wq.n) {
                r = (int)write(p->wfd, p->wq.b + p->wpos,
                               (size_t)(p->wq.n - p->wpos));
                if (r > 0) {
                        p->wpos += r;
                        continue;
                }
                if (r < 0 && errno == EINTR) continue;
                if (r < 0 && errno == EAGAIN) return;
                close_wfd(p); /* EPIPE: the child stopped reading */
                p->wq.n = p->wpos = 0;
                return;
        }
        if (p->wpos >= p->wq.n) {
                p->wq.n = p->wpos = 0;
                if (p->close_wr) close_wfd(p);
        }
}

void proc_tick(void) {
        EdProc *p, *nx;
        long t;
        int st, r;

restart:
        t = now_ms();
        for (p = procs; p; p = nx) {
                nx = p->next;
                flush_writes(p);
                if (p->o.timeout_ms > 0 && !p->stopping &&
                    t - p->t_start >= p->o.timeout_ms)
                        begin_stop(p);
                if (p->stopping && p->t_kill && t >= p->t_kill && !p->reaped) {
                        signal_group(p, SIGKILL);
                        p->t_kill = 0;
                }
                if (!p->reaped) {
                        r = (int)waitpid(p->pid, &st, WNOHANG);
                        if (r == p->pid) {
                                p->reaped = 1;
                                p->status = st;
                        } else if (r < 0 && errno != EINTR) {
                                p->reaped = 1;
                                p->status = 0;
                        }
                }
                if (p->reaped && p->eof) {
                        finish(p);
                        goto restart; /* the callback may have changed the list
                                       */
                }
                if (p->reaped && !p->eof && p->rfd >= 0) {
                        /* the child is gone; a grandchild may keep the pipe
                         * open. read what is left, then give up on EOF after
                         * the kill grace */
                        if (!p->t_kill)
                                p->t_kill = t + KILL_GRACE;
                        else if (t >= p->t_kill) {
                                ed_unwatch(p->rfd);
                                close(p->rfd);
                                p->rfd = -1;
                                p->eof = 1;
                        }
                }
        }
}

int proc_active(void) { return procs != NULL; }

EdProc* ed_proc_start(const char* const argv[], const EdProcOpts* o) {
        EdProc* p;
        int out[2], in[2] = {-1, -1}, pid, fd, nul;

        if (!argv || !argv[0]) return NULL;
        if (pipe(out) < 0) return NULL;
        if (o && o->stdin_pipe && pipe(in) < 0) {
                close(out[0]);
                close(out[1]);
                return NULL;
        }
        pid = (int)fork();
        if (pid < 0) {
                close(out[0]);
                close(out[1]);
                if (in[0] >= 0) {
                        close(in[0]);
                        close(in[1]);
                }
                return NULL;
        }
        if (pid == 0) { /* only async-signal-safe calls from here to exec */
                setpgid(0, 0);
                signal(SIGPIPE, SIG_DFL);
                nul = open("/dev/null", O_RDWR);
                dup2(in[0] >= 0 ? in[0] : nul, 0);
                dup2(out[1], 1);
                dup2(o && o->merge_stderr ? out[1] : nul, 2);
                for (fd = 3; fd < 1024; fd++) close(fd);
                if (o && o->cwd && chdir(o->cwd) < 0) _exit(127);
                execvp(argv[0], (char* const*)argv);
                _exit(127);
        }
        setpgid(pid, pid); /* also from the parent: no race with a quick kill */
        close(out[1]);
        if (in[0] >= 0) close(in[0]);
        p = (EdProc*)xrealloc(NULL, sizeof *p);
        memset(p, 0, sizeof *p);
        if (o) p->o = *o;
        p->pid     = pid;
        p->owner   = cur_owner;
        p->epoch   = epoch_now;
        p->rfd     = out[0];
        p->wfd     = in[1];
        p->t_start = now_ms();
        fcntl(p->rfd, F_SETFL, O_NONBLOCK);
        fcntl(p->rfd, F_SETFD, FD_CLOEXEC);
        if (p->wfd >= 0) {
                fcntl(p->wfd, F_SETFL, O_NONBLOCK);
                fcntl(p->wfd, F_SETFD, FD_CLOEXEC);
        }
        p->next = procs;
        procs   = p;
        if (!exit_hook) {
                atexit(kill_children);
                exit_hook = 1;
        }
        watch_add_core(p->rfd, proc_read);
        return p;
}

int ed_proc_write(EdProc* p, const char* buf, int n) {
        if (!p || p->wfd < 0 || p->close_wr || n <= 0) return 0;
        bput(&p->wq, buf, n);
        flush_writes(p);
        return 1;
}

void ed_proc_close_stdin(EdProc* p) {
        if (!p) return;
        p->close_wr = 1;
        flush_writes(p);
}

void ed_proc_stop(EdProc* p) {
        if (p) begin_stop(p);
}

void ed_proc_stop_all(void) {
        EdProc* p;
        for (p = procs; p; p = p->next) begin_stop(p);
}

int ed_proc_pid(EdProc* p) { return p ? p->pid : 0; }

void* ed_proc_user(EdProc* p) { return p ? p->o.user : NULL; }

/* a script was disabled: its children go too */
void proc_stop_owner(int owner) {
        EdProc* p;
        for (p = procs; p; p = p->next)
                if (p->owner == owner) begin_stop(p);
}

/* a new configuration starts a new epoch; once it is active, the children of
 * the previous scripts (language server, shell, requests) are stopped */
int proc_next_epoch(void) { return ++epoch_now; }

void proc_stop_before(int epoch) {
        EdProc* p;
        for (p = procs; p; p = p->next)
                if (p->owner > 0 && p->epoch < epoch) begin_stop(p);
}
