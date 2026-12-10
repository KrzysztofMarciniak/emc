#include "core.h"

/* scroll the text of a floating window by n lines (negative: up) */
void ed_float_scroll(int id, int lines) {
        int i, bi, max;
        for (i = 0; i < MAXFLOAT; i++) {
                if (!floats[i].used || floats[i].id != id) continue;
                bi = buf_by_id(floats[i].buf_id);
                if (bi < 0) return;
                max = bufs[bi]->nrows - 1;
                floats[i].top += lines;
                if (floats[i].top > max) floats[i].top = max;
                if (floats[i].top < 0) floats[i].top = 0;
                need_redraw = 1;
        }
}
