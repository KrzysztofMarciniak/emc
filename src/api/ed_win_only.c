#include "core.h"

/* keep only the current window; the side panel stays */
void ed_win_only(void) {
        int i, side, width = 0, right = 0;
        win_init();
        zoomwin = -1;
        side    = side_win();
        if (side == curwin) {
                win_activate(main_win());
        }
        if (side >= 0) {
                width = wins[side].node->fix;
                right = wins[side].node->par->b == wins[side].node;
        }
        wins[curwin].cx   = CB->cx;
        wins[curwin].cy   = CB->cy;
        wins[curwin].roff = roff;
        wins[curwin].coff = coff;
        wins[curwin].buf  = curbuf;
        node_free(root);
        root = node_new(NULL, curwin);
        for (i = 0; i < MAXWIN; i++)
                if (i != curwin && i != side) wins[i].used = 0;
        wins[curwin].node = root;
        nwins             = 1;
        if (side >= 0) {
                Node *m = root, *s = node_new(NULL, side);
                root       = node_new(NULL, -1);
                root->vert = 1;
                root->a    = right ? m : s;
                root->b    = right ? s : m;
                m->par = s->par  = root;
                s->fix           = width;
                wins[side].node  = s;
                nwins            = 2;
        }
        need_redraw = 1;
}
