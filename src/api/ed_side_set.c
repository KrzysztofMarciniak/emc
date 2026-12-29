#include "core.h"

/* like ed_buf_set, but the cursor and scroll of the side panel are kept */
void ed_side_set(const char* text) {
        int w = side_win(), i, y, top;
        if (w < 0) return;
        i   = wins[w].buf;
        y   = w == curwin ? CB->cy : wins[w].cy;
        top = w == curwin ? roff : wins[w].roff;
        ed_buf_set(bufs[i]->name, text);
        if (y >= bufs[i]->nrows) y = bufs[i]->nrows - 1;
        if (top > y) top = y;
        if (w == curwin) {
                CB->cy = y;
                roff   = top;
        } else {
                wins[w].cy   = y;
                wins[w].roff = top;
        }
}
