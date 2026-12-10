#include "core.h"

void ed_center_cursor_set(int on) {
        center_cursor = on != 0;
        if (!center_cursor && roff < 0) roff = 0;
        need_redraw = 1;
}
