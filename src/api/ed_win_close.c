#include "core.h"

int ed_win_close(void) {
        Node *leaf, *par, *sib;
        int o[MAXWIN], c = 0, dead;
        win_init();
        if (nwins < 2) {
                setmsg("only one window");
                return 0;
        }
        leaf = wins[curwin].node;
        if (!leaf->fix && side_win() >= 0 && nwins == 2) {
                setmsg("only one window");
                return 0;
        }
        par  = leaf->par;
        sib  = (par->a == leaf) ? par->b : par->a;
        dead = curwin;
        if (sib->win >= 0) {
                par->win = sib->win;
                par->a = par->b     = NULL;
                wins[par->win].node = par;
        } else {
                par->win    = -1;
                par->vert   = sib->vert;
                par->a      = sib->a;
                par->b      = sib->b;
                par->a->par = par;
                par->b->par = par;
        }
        free(sib);
        free(leaf);
        wins[dead].used = 0;
        nwins--;
        leaves(par, o, &c);
        curwin = o[0];
        win_load(o[0]);
        need_redraw = 1;
        return 1;
}
