#include "core.h"

/* wrap long lines at the window edge instead of scrolling sideways. the
 * setting belongs to the buffer. the text is not changed, only drawn
 * differently; up/down still move by buffer line. */
void ed_wrap_set(int on) {
        if (curbuf < 0) return;
        bufs[curbuf]->wrap = on ? 1 : 0;
        coff               = 0;
        need_redraw        = 1;
}
