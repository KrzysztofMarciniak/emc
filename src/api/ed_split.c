#include "core.h"

int ed_split(int vertical) {
        Node *n, *na, *nb;
        int k;
        win_init();
        zoomwin = -1;
        layout(root, 0, 0, sr - 1, sc); /* sizes may be stale between redraws */
        n = wins[curwin].node;
        if (n->fix) {
                setmsg("cannot split the side panel");
                return 0;
        }
        if (vertical ? n->w < 21 : n->h < 6) {
                setmsg("window too small");
                return 0;
        }
        for (k = 0; k < MAXWIN && wins[k].used; k++);
        if (k == MAXWIN) {
                setmsg("too many windows");
                return 0;
        }
        wins[curwin].cx   = CB->cx;
        wins[curwin].cy   = CB->cy;
        wins[curwin].roff = roff;
        wins[curwin].coff = coff;
        wins[curwin].buf  = curbuf;
        wins[k]           = wins[curwin];
        na                = node_new(n, curwin);
        nb                = node_new(n, k);
        n->a              = na;
        n->b              = nb;
        n->win            = -1;
        n->vert           = vertical;
        wins[curwin].node = na;
        wins[k].node      = nb;
        nwins++;
        need_redraw = 1;
        return 1;
}
