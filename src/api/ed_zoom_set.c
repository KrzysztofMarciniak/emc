#include "core.h"

void ed_zoom_set(int on) {
        win_init();
        if (on && nwins < 2) {
                setmsg("only one window");
                return;
        }
        zoomwin     = on ? curwin : -1;
        need_redraw = 1;
}
