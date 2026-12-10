#include "core.h"

void ed_hl_clear(int tag) {
        int i, t = 0;
        for (i = 0; i < nspans; i++) {
                if (spans[i].buf == curbuf && (tag < 0 || spans[i].tag == tag))
                        continue;
                spans[t++] = spans[i];
        }
        nspans      = t;
        need_redraw = 1;
}
