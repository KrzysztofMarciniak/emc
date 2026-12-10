/* recover.c - modified buffers are never only in memory.
 *
 *  autosave: a buffer that changed is written to the recovery directory 5 s
 *  after the last change (30 s at most while typing continues), by a worker
 *  thread, atomically. the file is removed when the buffer is saved or killed.
 *
 *  crash dump: on a fatal signal (and SIGTERM/SIGHUP) every modified buffer is
 *  written with plain write() calls, no malloc, no stdio, and the terminal is
 *  restored. best effort: if the heap is corrupt it may fail, the autosave
 *  files are the fallback.
 *
 *  files: <dir>/p<pid>-b<buffer id>.rec = "emc-recover 1\nname: ..\nfile:
 * ..\n\n" + text. a file whose pid is dead belongs to a crashed session (see
 * scripts/recover.c). */
#include <signal.h>

#include "core.h"

#define IDLE_MS 5000
#define MAX_MS 30000

static char rdir[512];
static long last_tick;
static volatile sig_atomic_t in_emergency;

const char* recover_dir(void) { return rdir; }

/* mkdir -p, mode 0700 */
static int mkpath(char* p) {
        char* s;
        for (s = p + 1; *s; s++) {
                if (*s != '/') continue;
                *s = 0;
                if (mkdir(p, 0700) < 0 && errno != EEXIST) {
                        *s = '/';
                        return -1;
                }
                *s = '/';
        }
        return (mkdir(p, 0700) < 0 && errno != EEXIST) ? -1 : 0;
}

void recover_init(void) {
        const char *x = getenv("XDG_STATE_HOME"), *h = getenv("HOME");
        char t[512];

        rdir[0] = 0;
        if (x && x[0] == '/')
                snprintf(t, sizeof t, "%s/emc/recover", x);
        else if (h && h[0])
                snprintf(t, sizeof t, "%s/.local/state/emc/recover", h);
        else
                return;
        if (mkpath(t) < 0) return;
        snprintf(rdir, sizeof rdir, "%s", t);
}

static void rec_path(Buffer* b, char* out, size_t n) {
        snprintf(out, n, "%s/p%d-b%d.rec", rdir, (int)getpid(), b->id);
}

/* the buffer is saved or gone: its recovery file is not needed any more */
void recover_forget(Buffer* b) {
        char p[640];
        if (!rdir[0] || !b->rec_exists) return;
        rec_path(b, p, sizeof p);
        unlink(p);
        b->rec_exists = 0;
        b->rec_mod    = b->modcount;
}

typedef struct {
        char path[640];
        char* data;
        size_t n;
        int buf_id, modcount;
} RJob;

static void rec_work(void* arg) {
        RJob* j = (RJob*)arg;
        char err[128];
        if (write_atomic(j->path, j->data, j->n, 0600, err, (int)sizeof err) <
            0)
                j->modcount = -1;
}

static void rec_done(void* arg, int ok) {
        RJob* j = (RJob*)arg;
        int i   = ok ? buf_by_id(j->buf_id) : -1;
        if (i >= 0) {
                bufs[i]->rec_pending = 0;
                if (j->modcount >= 0) {
                        bufs[i]->rec_mod    = j->modcount;
                        bufs[i]->rec_exists = 1;
                        bufs[i]->rec_time   = mono_ms();
                }
                if (!bufs[i]->dirty) recover_forget(bufs[i]);
        } else if (ok == 0 && j->modcount >= 0)
                unlink(j->path); /* the buffer was killed meanwhile */
        free(j->data);
        free(j);
}

static void rec_start(Buffer* b) {
        RJob* j = (RJob*)xrealloc(NULL, sizeof *j);
        Buf t;
        int r;
        char hdr[700];

        memset(j, 0, sizeof *j);
        rec_path(b, j->path, sizeof j->path);
        j->buf_id   = b->id;
        j->modcount = b->modcount;
        t.b         = NULL;
        t.n         = 0;
        t.cap       = 0;
        snprintf(hdr, sizeof hdr, "emc-recover 1\nname: %s\nfile: %s\n\n",
                 b->name, b->fname);
        bs(&t, hdr);
        for (r = 0; r < b->nrows; r++) {
                bput(&t, b->rows[r].s, b->rows[r].n);
                if (r < b->nrows - 1) bc(&t, '\n');
        }
        j->data        = t.b;
        j->n           = (size_t)t.n;
        b->rec_pending = 1;
        if (!pool_submit(rec_work, j, NULL, rec_done,
                         b->id)) { /* queue full: try again next tick */
                b->rec_pending = 0;
                free(j->data);
                free(j);
        }
}

/* called every pump round; looks at the buffers at most once a second */
void recover_tick(void) {
        long t = mono_ms();
        int i;
        Buffer* b;

        if (!rdir[0] || t - last_tick < 1000) return;
        last_tick = t;
        for (i = 0; i < nbufs; i++) {
                b = bufs[i];
                if (b->rec_pending) continue;
                if (!b->dirty) {
                        recover_forget(b);
                        continue;
                }
                if (b->last_mod != b->modcount) {
                        b->last_mod    = b->modcount;
                        b->last_change = t;
                }
                if (b->rec_mod == b->modcount && b->rec_exists)
                        continue; /* up to date */
                if (t - b->last_change >= IDLE_MS ||
                    (b->rec_time && t - b->rec_time >= MAX_MS) ||
                    (!b->rec_time && t - b->last_change >= IDLE_MS))
                        rec_start(b);
        }
}

/* ---- crash dump: only async-signal-safe calls ---- */

static void put(int fd, const char* s, size_t n) {
        while (n > 0) {
                ssize_t r = write(fd, s, n);
                if (r < 0 && errno == EINTR) continue;
                if (r <= 0) return;
                s += r;
                n -= (size_t)r;
        }
}

static void puts_fd(int fd, const char* s) {
        size_t n = 0;
        while (s[n]) n++;
        put(fd, s, n);
}

static size_t itoa_safe(int v, char* out) {
        char t[12];
        size_t n = 0, i;
        if (v < 0) v = 0;
        do {
                t[n++] = (char)('0' + v % 10);
                v /= 10;
        } while (v);
        for (i = 0; i < n; i++) out[i] = t[n - 1 - i];
        return n;
}

void recover_emergency(void) {
        char path[640];
        size_t n, l;
        int i, j, fd;
        Buffer* b;

        if (!rdir[0] || in_emergency) return;
        in_emergency = 1;
        for (i = 0; i < nbufs && i < MAXBUF; i++) {
                b = bufs[i];
                if (!b || !b->dirty || !b->rows || b->nrows < 1 ||
                    b->nrows > 100000000)
                        continue;
                for (n = 0; rdir[n]; n++) path[n] = rdir[n];
                path[n++] = '/';
                path[n++] = 'p';
                n += itoa_safe((int)getpid(), path + n);
                path[n++] = '-';
                path[n++] = 'b';
                n += itoa_safe(b->id, path + n);
                for (l = 0; ".rec"[l]; l++) path[n++] = ".rec"[l];
                path[n] = 0;
                fd      = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
                if (fd < 0) continue;
                puts_fd(fd, "emc-recover 1\nname: ");
                puts_fd(fd, b->name);
                puts_fd(fd, "\nfile: ");
                puts_fd(fd, b->fname);
                puts_fd(fd, "\n\n");
                for (j = 0; j < b->nrows; j++) {
                        if (b->rows[j].s && b->rows[j].n >= 0)
                                put(fd, b->rows[j].s, (size_t)b->rows[j].n);
                        if (j < b->nrows - 1) put(fd, "\n", 1);
                }
                close(fd);
        }
}
