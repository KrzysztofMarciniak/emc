/* text.c - row/char editing of the current buffer. */
#include "core.h"

void row_insert(int at, const char *s, int n)
{
    Row r;
    r.s = sdup(s, n);
    r.n = n;
    rows = (Row *)xrealloc(rows, sizeof(Row) * (size_t)(nrows + 1));
    memmove(&rows[at + 1], &rows[at], sizeof(Row) * (size_t)(nrows - at));
    rows[at] = r;
    nrows++;
}

void row_free(int at)
{
    free(rows[at].s);
    memmove(&rows[at], &rows[at + 1], sizeof(Row) * (size_t)(nrows - at - 1));
    nrows--;
}

void insert_char(int c)
{
    Row *r = &rows[cy];
    char ch = (char)c;
    undo_rec(1, cy, cx, &ch, 1);
    r->s = (char *)xrealloc(r->s, (size_t)r->n + 2);
    memmove(r->s + cx + 1, r->s + cx, (size_t)(r->n - cx + 1));
    r->s[cx] = (char)c;
    r->n++;
    cx++;
    dirty = 1;
    modcount++;
    need_redraw = 1;
}

void insert_nl(void)
{
    Row *r = &rows[cy];
    undo_rec(1, cy, cx, "\n", 1);
    row_insert(cy + 1, r->s + cx, r->n - cx);
    r = &rows[cy];
    r->n = cx;
    r->s[cx] = 0;
    cy++;
    cx = 0;
    dirty = 1;
    modcount++;
    need_redraw = 1;
}

void del_char(void)
{
    Row *r = &rows[cy];
    Row *q;
    if (cx < r->n) {
        undo_rec(0, cy, cx, r->s + cx, 1);
        memmove(r->s + cx, r->s + cx + 1, (size_t)(r->n - cx));
        r->n--;
        dirty = 1;
    modcount++;
    need_redraw = 1;
    } else if (cy < nrows - 1) {
        undo_rec(0, cy, cx, "\n", 1);
        q = &rows[cy + 1];
        r->s = (char *)xrealloc(r->s, (size_t)(r->n + q->n + 1));
        memcpy(r->s + r->n, q->s, (size_t)q->n + 1);
        r->n += q->n;
        row_free(cy + 1);
        dirty = 1;
    modcount++;
    need_redraw = 1;
    }
}
