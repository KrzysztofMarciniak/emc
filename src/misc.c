/* misc.c - small helpers: errors, memory, growable buffers, messages. */
#include "core.h"

/* a watch that belongs to the core (the job pipe, child output), not to the
 * script that happened to be running */
void watch_add_core(int fd, void (*fn)(int)) {
        int saved = cur_owner;
        cur_owner = 0;
        ed_watch(fd, fn);
        cur_owner = saved;
}

long mono_ms(void) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

void raw_off(void) {
        if (raw_flag) {
                raw_flag = 0;
                tcsetattr(0, TCSAFLUSH, &orig);
                write(1, "\x1b[?1049l", 8);
        }
}

/* fatal error: modified buffers are written to the recovery directory first */
void die(const char* m) {
        recover_emergency();
        raw_off();
        fprintf(stderr, "emc: %s\n", m);
        exit(1);
}

void* xrealloc(void* p, size_t n) {
        p = realloc(p, n ? n : 1);
        if (!p) die("out of memory");
        return p;
}

char* sdup(const char* s, int n) {
        char* p = (char*)xrealloc(NULL, (size_t)n + 1);
        if (n) memcpy(p, s, (size_t)n);
        p[n] = 0;
        return p;
}

void bput(Buf* a, const char* s, int n) {
        if (a->n + n > a->cap) {
                a->cap = (a->n + n) * 2 + 64;
                a->b   = (char*)xrealloc(a->b, (size_t)a->cap);
        }
        if (n) memcpy(a->b + a->n, s, (size_t)n);
        a->n += n;
}

void bs(Buf* a, const char* s) { bput(a, s, (int)strlen(s)); }

void bc(Buf* a, int c) {
        char ch = (char)c;
        bput(a, &ch, 1);
}

void setmsg(const char* s) {
        strncpy(msg, s, sizeof msg - 1);
        msg[sizeof msg - 1] = 0;
        need_redraw         = 1;
}

/* append the whole file to out as bytes, dropping '\r' when drop_cr. 0 if it
 * cannot be opened */
int read_file(const char* path, Buf* out, int drop_cr) {
        FILE* fp = fopen(path, "rb");
        char tmp[8192];
        size_t n, i;
        if (!fp) return 0;
        while ((n = fread(tmp, 1, sizeof tmp, fp)) > 0) {
                if (!drop_cr) {
                        bput(out, tmp, (int)n);
                        continue;
                }
                for (i = 0; i < n; i++)
                        if (tmp[i] != '\r') bc(out, tmp[i]);
        }
        fclose(fp);
        return 1;
}

/* the file as a NUL terminated string (malloc'd), NULL if it cannot be opened
 */
char* read_all(const char* path) {
        Buf b;
        b.b   = NULL;
        b.n   = 0;
        b.cap = 0;
        if (!read_file(path, &b, 0)) return NULL;
        bc(&b, 0);
        return b.b;
}

void clamp_pos(int* y, int* x) {
        if (*y < 0) {
                *y = 0;
                *x = 0;
        }
        if (*y >= CB->nrows) {
                *y = CB->nrows - 1;
                *x = CB->rows[*y].n;
        }
        if (*x < 0) *x = 0;
        if (*x > CB->rows[*y].n) *x = CB->rows[*y].n;
        *x = u8_snap(CB->rows[*y].s, CB->rows[*y].n, *x);
}

void order_pos(int* y0, int* x0, int* y1, int* x1) {
        int t;
        clamp_pos(y0, x0);
        clamp_pos(y1, x1);
        if (*y1 < *y0 || (*y1 == *y0 && *x1 < *x0)) {
                t   = *y0;
                *y0 = *y1;
                *y1 = t;
                t   = *x0;
                *x0 = *x1;
                *x1 = t;
        }
}

/* make room for need elements of size bytes; the capacity doubles */
void* vec_grow(void* p, int* cap, int need, size_t size) {
        int c = *cap ? *cap : 16;
        while (c < need) c *= 2;
        *cap = c;
        return xrealloc(p, size * (size_t)c);
}
