/* window.c - window tree (splits). */
#include "core.h"

Node* node_new(Node* par, int win) {
        Node* n = (Node*)xrealloc(NULL, sizeof *n);
        memset(n, 0, sizeof *n);
        n->par = par;
        n->win = win;
        return n;
}

void win_init(void) {
        if (root) return;
        memset(wins, 0, sizeof wins);
        root         = node_new(NULL, 0);
        wins[0].used = 1;
        wins[0].buf  = curbuf;
        wins[0].node = root;
        nwins        = 1;
        curwin       = 0;
}

void layout(Node* n, int y, int x, int h, int w) {
        int h1, w1;
        n->y = y;
        n->x = x;
        n->h = h;
        n->w = w;
        if (n->win >= 0) return;
        if (!n->vert) {
                h1 = h / 2;
                layout(n->a, y, x, h1, w);
                layout(n->b, y + h1, x, h - h1, w);
        } else {
                w1 = (w - 1) / 2;
                if (n->a->fix) w1 = n->a->fix < w1 ? n->a->fix : w1;
                if (n->b->fix && n->b->fix < w1) w1 = w - 1 - n->b->fix;
                layout(n->a, y, x, h, w1);
                layout(n->b, y, x + w1 + 1, h, w - w1 - 1);
        }
}

void leaves(Node* n, int* out, int* cnt) {
        if (n->win >= 0) {
                out[(*cnt)++] = n->win;
                return;
        }
        leaves(n->a, out, cnt);
        leaves(n->b, out, cnt);
}

void win_activate(int w) {
        Win* W;
        if (w < 0 || w >= MAXWIN || !wins[w].used) return;
        wins[curwin].cx   = CB->cx;
        wins[curwin].cy   = CB->cy;
        wins[curwin].roff = roff;
        wins[curwin].coff = coff;
        wins[curwin].buf  = curbuf;
        if (w == curwin) return;
        buf_save();
        W      = &wins[w];
        curwin = w;
        if (W->buf != curbuf) {
                prevbuf = curbuf;
                buf_load(W->buf);
        }
        CB->cy = W->cy;
        CB->cx = W->cx;
        roff   = W->roff;
        coff   = W->coff;
        if (CB->cy >= CB->nrows) CB->cy = CB->nrows - 1;
        if (CB->cy < 0) CB->cy = 0;
        if (CB->cx > CB->rows[CB->cy].n) CB->cx = CB->rows[CB->cy].n;
        need_redraw = 1;
}

void node_free(Node* n) {
        if (!n) return;
        node_free(n->a);
        node_free(n->b);
        free(n);
}

int side_win(void) {
        int i;
        for (i = 0; root && i < MAXWIN; i++)
                if (wins[i].used && wins[i].node->fix) return i;
        return -1;
}

int main_win(void) {
        int o[MAXWIN], c = 0, i;
        if (!root) return -1;
        leaves(root, o, &c);
        for (i = 0; i < c; i++)
                if (!wins[o[i]].node->fix) return o[i];
        return -1;
}

void win_load(int w) {
        Win* W = &wins[w];
        curwin = w;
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
        need_redraw = 1;
}
