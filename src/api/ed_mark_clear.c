#include "core.h"

void ed_mark_clear(void) {
        mky         = -1;
        shiftmark   = 0;
        need_redraw = 1;
}
