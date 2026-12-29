#include "core.h"

void ed_side_close(void) {
        int side = side_win(), back = curwin;
        if (side < 0 || nwins < 2) return;
        if (back == side) back = main_win();
        zoomwin = -1;
        win_activate(side);
        ed_win_close();
        win_activate(back);
}
