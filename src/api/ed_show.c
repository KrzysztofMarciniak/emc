#include "core.h"

/* show a buffer in another window (splitting if needed); focus stays */
void ed_show(const char* name) {
        int i = buf_new(name), k;
        if (i < 0) return;
        win_init();
        zoomwin = -1;
        if (side_win() == curwin) win_activate(main_win());
        if (nwins - (side_win() >= 0) < 2 && !ed_split(0)) return;
        for (k = 0; k < MAXWIN; k++)
                if (wins[k].used && k != curwin && !wins[k].node->fix) break;
        wins[k].buf = i;
        wins[k].cx = wins[k].cy = wins[k].roff = wins[k].coff = 0;
        need_redraw                                           = 1;
}
