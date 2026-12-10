#include "core.h"

void ed_hl_add(int tag, int y, int x0, int x1, const char* sgr) {
        Span* p;
        if (y >= 0 && y < CB->nrows &&
            x0 >= 0) { /* never start or end inside a character */
                x0 = u8_snap(CB->rows[y].s, CB->rows[y].n, x0);
                x1 = u8_snap_up(CB->rows[y].s, CB->rows[y].n, x1);
        }
        if (x1 <= x0 || nspans >= MAXSPAN) return;
        p      = VEC_ADD(spans, nspans, capspans);
        p->buf = curbuf;
        p->tag = tag;
        p->y   = y;
        p->x0  = x0;
        p->x1  = x1;
        strncpy(p->sgr, sgr ? sgr : "7", sizeof p->sgr - 1);
        p->sgr[sizeof p->sgr - 1] = 0;
        need_redraw               = 1;
}
