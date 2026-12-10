#include "core.h"

void ed_win_only(void) {
        int i;
        win_init();
        zoomwin           = -1;
        wins[curwin].cx   = CB->cx;
        wins[curwin].cy   = CB->cy;
        wins[curwin].roff = roff;
        wins[curwin].coff = coff;
        node_free(root);
        root = node_new(NULL, curwin);
        for (i = 0; i < MAXWIN; i++)
                if (i != curwin) wins[i].used = 0;
        wins[curwin].node = root;
        nwins             = 1;
        need_redraw       = 1;
}
