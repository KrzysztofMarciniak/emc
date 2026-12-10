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
        { /* load the new active window (its buffer may differ) */
                Win* W = &wins[curwin];
                buf_save();
                if (W->buf != curbuf) {
                        prevbuf = curbuf;
                        buf_load(W->buf);
                }
                CB->cy = W->cy;
                CB->cx = W->cx;
                roff   = W->roff;
                coff   = W->coff;
                if (CB->cy >= CB->nrows) CB->cy = CB->nrows - 1;
                if (CB->cx > CB->rows[CB->cy].n) CB->cx = CB->rows[CB->cy].n;
        }
        need_redraw = 1;
        return 1;
}
