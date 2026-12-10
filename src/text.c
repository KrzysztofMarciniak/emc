/* text.c - row/char editing of the current buffer. */
#include "core.h"

void row_insert(int at, const char* s, int n) {
        Row r;
        r.s = sdup(s, n);
        r.n = n;
        CB->rows =
            (Row*)xrealloc(CB->rows, sizeof(Row) * (size_t)(CB->nrows + 1));
        memmove(&CB->rows[at + 1], &CB->rows[at],
                sizeof(Row) * (size_t)(CB->nrows - at));
        CB->rows[at] = r;
        CB->nrows++;
}

void row_free(int at) {
        free(CB->rows[at].s);
        memmove(&CB->rows[at], &CB->rows[at + 1],
                sizeof(Row) * (size_t)(CB->nrows - at - 1));
        CB->nrows--;
}

/* every edit ends here: modified flag, change counter, redraw */
static void changed(void) {
        CB->dirty = 1;
        CB->modcount++;
        need_redraw = 1;
}

/* insert n bytes (no newline among them) at the cursor as one edit */
void insert_bytes(const char* s, int n) {
        Row* r = &CB->rows[CB->cy];
        if (n <= 0) return;
        undo_rec(1, CB->cy, CB->cx, s, n);
        r->s = (char*)xrealloc(r->s, (size_t)(r->n + n + 1));
        memmove(r->s + CB->cx + n, r->s + CB->cx, (size_t)(r->n - CB->cx + 1));
        memcpy(r->s + CB->cx, s, (size_t)n);
        r->n += n;
        CB->cx += n;
        changed();
}

/* one raw byte (ed_insert goes through here) */
void insert_char(int c) {
        char ch = (char)c;
        insert_bytes(&ch, 1);
}

/* one character, encoded as UTF-8 */
void insert_cp(int cp) {
        char b[4];
        int n = u8_enc(cp, b);
        if (n) insert_bytes(b, n);
}

void insert_nl(void) {
        Row* r = &CB->rows[CB->cy];
        undo_rec(1, CB->cy, CB->cx, "\n", 1);
        row_insert(CB->cy + 1, r->s + CB->cx, r->n - CB->cx);
        r            = &CB->rows[CB->cy];
        r->n         = CB->cx;
        r->s[CB->cx] = 0;
        CB->cy++;
        CB->cx = 0;
        changed();
}

/* remove n bytes after the cursor inside its line */
static void cut_in_row(int n) {
        Row* r = &CB->rows[CB->cy];
        undo_rec(0, CB->cy, CB->cx, r->s + CB->cx, n);
        memmove(r->s + CB->cx, r->s + CB->cx + n,
                (size_t)(r->n - CB->cx - n + 1));
        r->n -= n;
        changed();
}

/* the line break at the end of the cursor's line: the next line joins this one
 */
static void join_next(void) {
        Row *r = &CB->rows[CB->cy], *q = &CB->rows[CB->cy + 1];
        undo_rec(0, CB->cy, CB->cx, "\n", 1);
        r->s = (char*)xrealloc(r->s, (size_t)(r->n + q->n + 1));
        memcpy(r->s + r->n, q->s, (size_t)q->n + 1);
        r->n += q->n;
        row_free(CB->cy + 1);
        changed();
}

/* one byte or the line break. exact, so undo can replay what it recorded */
void del_char(void) {
        if (CB->cx < CB->rows[CB->cy].n)
                cut_in_row(1);
        else if (CB->cy < CB->nrows - 1)
                join_next();
}

/* the whole character (or the line break) after the cursor. returns the
 * bytes removed, 0 at the end of the buffer. */
int del_cp(void) {
        Row* r = &CB->rows[CB->cy];
        int l;
        if (CB->cx < r->n) {
                l = u8_clen(r->s + CB->cx, r->n - CB->cx);
                cut_in_row(l);
                return l;
        }
        if (CB->cy < CB->nrows - 1) {
                join_next();
                return 1;
        }
        return 0;
}
