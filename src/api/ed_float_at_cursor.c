#include "core.h"

#define MAXW 60
#define MAXH 15

/* a floating window sized to its text and placed next to the cursor: below it,
 * or above when there is no room below */
int ed_float_at_cursor(const char* buf, int flags) {
        int i = buf_find(buf), j, w = 0, h, c, y, b;
        Buffer* p;

        if (i < 0) return 0;
        p = bufs[i];
        b = (flags & 1) ? 2 : 0;
        for (j = 0; j < p->nrows && j < 200; j++) {
                c = u8_col(p->rows[j].s, p->rows[j].n, p->rows[j].n);
                if (c > w) w = c;
        }
        if (w > MAXW) w = MAXW;
        if (w < 8) w = 8;
        h = p->nrows < MAXH ? p->nrows : MAXH;
        if ((flags & 4) && h < MAXH) { /* wrapped: long lines take more rows */
                for (j = 0, h = 0; j < p->nrows && h < MAXH; j++) {
                        c = u8_col(p->rows[j].s, p->rows[j].n, p->rows[j].n);
                        h += c > MAXW ? (c + MAXW - 1) / MAXW : 1;
                }
                if (h > MAXH) h = MAXH;
        }
        w += b;
        h += b;
        y = cursor_row + 1;
        if (y + h > sr - 1 && cursor_row - h >= 0) y = cursor_row - h;
        return float_open(buf, y, cursor_col, h, w, flags);
}
