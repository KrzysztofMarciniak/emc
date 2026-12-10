#include "core.h"

void ed_recenter(void) {
        roff = CB->cy - curth / 2;
        if (roff < 0) roff = 0;
        need_redraw = 1;
}
