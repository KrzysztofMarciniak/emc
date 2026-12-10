#include "core.h"

/* a position inside a multi-byte character moves to the start of it */
void ed_goto(int y, int x) {
        if (y < 0) y = 0;
        if (y >= CB->nrows) y = CB->nrows - 1;
        need_redraw = 1;
        CB->cy      = y;
        if (x < 0) x = 0;
        if (x > CB->rows[CB->cy].n) x = CB->rows[CB->cy].n;
        CB->cx = u8_snap(CB->rows[CB->cy].s, CB->rows[CB->cy].n, x);
}
