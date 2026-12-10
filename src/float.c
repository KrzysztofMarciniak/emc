/* float.c - floating windows: the table and the key handling. drawing is in
 * screen.c (floats_draw) because it uses the same pen as the windows. */
#include "core.h"

static int next_id = 1;

/* where the box goes: clamping to the screen happens when it is drawn, so it
 * follows a resize. h / w 0: fit the text (up to 15 rows, 60 columns). */
int float_open(const char* buf, int y, int x, int h, int w, int flags) {
        int bi = buf_find(buf), i, j, c;
        Buffer* b;
        Float* f = NULL;

        if (bi < 0) return 0;
        b = bufs[bi];
        for (i = 0; i < MAXFLOAT; i++)
                if (!floats[i].used) {
                        f = &floats[i];
                        break;
                }
        if (!f) return 0;
        if (w <= 0) {
                w = 8;
                for (j = 0; j < b->nrows && j < 200; j++) {
                        c = u8_col(b->rows[j].s, b->rows[j].n, b->rows[j].n);
                        if (c > w) w = c;
                }
                if (w > 60) w = 60;
                if (flags & 1) w += 2;
        }
        if (h <= 0) {
                h = b->nrows < 15 ? b->nrows : 15;
                if (flags & 1) h += 2;
        }
        memset(f, 0, sizeof *f);
        f->used     = 1;
        f->id       = next_id++;
        f->buf_id   = b->id;
        f->y        = y;
        f->x        = x;
        f->h        = h;
        f->w        = w;
        f->flags    = flags;
        need_redraw = 1;
        return f->id;
}

/* called with every key before it is handled: floats go away unless sticky;
 * sticky ones close on C-g */
void floats_on_key(int k) {
        int i;
        for (i = 0; i < MAXFLOAT; i++) {
                if (!floats[i].used) continue;
                if (!(floats[i].flags & 2) || k == 7) {
                        floats[i].used = 0;
                        need_redraw    = 1;
                }
        }
}
