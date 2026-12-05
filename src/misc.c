/* misc.c - small helpers: errors, memory, growable buffers, messages. */
#include "core.h"

void raw_off(void)
{
    if (raw_flag) {
        raw_flag = 0;
        tcsetattr(0, TCSAFLUSH, &orig);
        write(1, "\x1b[?1049l", 8);
    }
}

void die(const char *m)
{
    raw_off();
    fprintf(stderr, "emc: %s\n", m);
    exit(1);
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) die("out of memory");
    return p;
}

char *sdup(const char *s, int n)
{
    char *p = (char *)xrealloc(NULL, (size_t)n + 1);
    if (n) memcpy(p, s, (size_t)n);
    p[n] = 0;
    return p;
}

void bput(Buf *a, const char *s, int n)
{
    if (a->n + n > a->cap) {
        a->cap = (a->n + n) * 2 + 64;
        a->b = (char *)xrealloc(a->b, (size_t)a->cap);
    }
    if (n) memcpy(a->b + a->n, s, (size_t)n);
    a->n += n;
}

void bs(Buf *a, const char *s) { bput(a, s, (int)strlen(s)); }

void bc(Buf *a, int c) { char ch = (char)c; bput(a, &ch, 1); }

void setmsg(const char *s)
{
    strncpy(msg, s, sizeof msg - 1);
    msg[sizeof msg - 1] = 0;
    need_redraw = 1;
}

char *read_all(const char *path)
{
    FILE *fp = fopen(path, "r");
    Buf b;
    int c;
    if (!fp) return NULL;
    b.b = NULL; b.n = 0; b.cap = 0;
    while ((c = fgetc(fp)) != EOF) bc(&b, c);
    bc(&b, 0);
    fclose(fp);
    return b.b;
}

void clamp_pos(int *y, int *x)
{
    if (*y < 0) { *y = 0; *x = 0; }
    if (*y >= nrows) { *y = nrows - 1; *x = rows[*y].n; }
    if (*x < 0) *x = 0;
    if (*x > rows[*y].n) *x = rows[*y].n;
}

void order_pos(int *y0, int *x0, int *y1, int *x1)
{
    int t;
    clamp_pos(y0, x0);
    clamp_pos(y1, x1);
    if (*y1 < *y0 || (*y1 == *y0 && *x1 < *x0)) {
        t = *y0; *y0 = *y1; *y1 = t;
        t = *x0; *x0 = *x1; *x1 = t;
    }
}
