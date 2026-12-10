#include "core.h"

/* the mark is one global position; the selection is mark..cursor, shown
 * in reverse video in the active window while the mark is set. */
void ed_mark_set(void) {
        markbuf     = curbuf;
        mky         = CB->cy;
        mkx         = CB->cx;
        shiftmark   = 0;
        need_redraw = 1;
}
