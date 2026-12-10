#include "core.h"

/* width > 0: the current buffer is drawn width columns wide with blank
 * margins on both sides (when the window is wider). 0 turns it off.
 * the setting belongs to the buffer, not to the editor. */
void ed_center_text_set(int width) {
        if (curbuf < 0) return;
        bufs[curbuf]->ctext_w = width > 0 ? width : 0;
        coff                  = 0;
        need_redraw           = 1;
}
