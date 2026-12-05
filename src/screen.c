/* screen.c - draws windows into a cell grid and flushes it to the tty. */
#include "core.h"

static int rx_of(Row *r, int x)
{
    int j, rx = 0;
    for (j = 0; j < x && j < r->n; j++) {
        if (r->s[j] == '\t') rx += 8 - (rx % 8);
        else rx++;
    }
    return rx;
}

static void put_cell(int y, int x, int ch, int sp)
{
    if (y < 0 || y >= sr - 1 || x < 0 || x >= sc) return;
    grid[y * sc + x].ch = (unsigned char)ch;
    grid[y * sc + x].sp = (short)sp;
}

static void render_win(int w, int *crow, int *ccol)
{
    Win *W = &wins[w];
    Node *n = W->node;
    Buffer *B = bufs[W->buf];
    int active = (w == curwin);
    int th = n->h - 1, ww = n->w, y, j, col, k, sp, nrs, rs[32], i, rx;
    int selact = 0, sy = 0, sx = 0, ey = 0, ex = 0, t;
    int *pcy, *pcx, *proff, *pcoff;
    unsigned char ch;
    char tmp[600];
    int len;

    if (th < 1) th = 1;
    pcy = active ? &cy : &W->cy;
    pcx = active ? &cx : &W->cx;
    proff = active ? &roff : &W->roff;
    pcoff = active ? &coff : &W->coff;
    if (*pcy >= B->nrows) *pcy = B->nrows - 1;
    if (*pcy < 0) *pcy = 0;
    if (*pcx > B->rows[*pcy].n) *pcx = B->rows[*pcy].n;
    rx = rx_of(&B->rows[*pcy], *pcx);
    if (centermode) {
        *proff = *pcy - th / 2;         /* may be < 0: blank lines above */
    } else {
        if (*proff < 0) *proff = 0;
        if (*pcy < *proff) *proff = *pcy;
        if (*pcy >= *proff + th) *proff = *pcy - th + 1;
    }
    if (rx < *pcoff) *pcoff = rx;
    if (rx >= *pcoff + ww) *pcoff = rx - ww + 1;
    if (active) curth = th;
    if (active && mky >= 0 && markbuf == W->buf) {
        if (mky >= B->nrows) mky = -1;
        else {
            if (mkx > B->rows[mky].n) mkx = B->rows[mky].n;
            sy = mky; sx = mkx; ey = *pcy; ex = *pcx;
            if (ey < sy || (ey == sy && ex < sx)) {
                t = sy; sy = ey; ey = t;
                t = sx; sx = ex; ex = t;
            }
            selact = 1;
        }
    }

    for (y = 0; y < th; y++) {
        i = *proff + y;
        if (i < 0) continue;
        if (i >= B->nrows) { put_cell(n->y + y, n->x, '~', -1); continue; }
        for (k = 0, nrs = 0; k < nspans && nrs < 32; k++)
            if (spans[k].buf == W->buf && spans[k].y == i) rs[nrs++] = k;
        col = 0;
        for (j = 0; j < B->rows[i].n; j++) {
            ch = (unsigned char)B->rows[i].s[j];
            sp = -1;
            for (k = 0; k < nrs; k++)
                if (j >= spans[rs[k]].x0 && j < spans[rs[k]].x1) { sp = rs[k]; break; }
            if (selact && (i > sy || (i == sy && j >= sx)) &&
                (i < ey || (i == ey && j < ex))) sp = -4;
            if (ch == '\t') {
                do {
                    if (col >= *pcoff && col < *pcoff + ww)
                        put_cell(n->y + y, n->x + col - *pcoff, ' ', sp);
                    col++;
                } while (col % 8);
            } else {
                if (col >= *pcoff && col < *pcoff + ww)
                    put_cell(n->y + y, n->x + col - *pcoff,
                             (ch < 32 || ch == 127) ? '?' : ch, sp);
                col++;
            }
        }
        if (selact && i >= sy && i < ey && (i > sy || sx <= B->rows[i].n) &&
            col >= *pcoff && col < *pcoff + ww)
            put_cell(n->y + y, n->x + col - *pcoff, ' ', -4);
    }
    len = snprintf(tmp, sizeof tmp, " -- %s%s  (%d,%d)  %d lines%s%s",
                   B->name, B->dirty ? " *" : "", *pcy + 1, *pcx + 1, B->nrows,
                   (active && zoomwin == w) ? "  [zoom]" : "",
                   centermode ? "  [center]" : "");
    if (active && prompting && hint[0])
        len = snprintf(tmp, sizeof tmp, " %s", hint);
    if (len > (int)sizeof tmp - 1) len = (int)sizeof tmp - 1;
    for (j = 0; j < ww; j++)
        put_cell(n->y + th, n->x + j, j < len ? tmp[j] : ' ', active ? -2 : -3);
    if (active) {
        *crow = n->y + (*pcy - *proff);
        *ccol = n->x + (rx - *pcoff);
    }
}

static void draw_seps(Node *n)
{
    int y;
    if (n->win >= 0) return;
    if (n->vert)
        for (y = n->y; y < n->y + n->h; y++)
            put_cell(y, n->a->x + n->a->w, '|', -2);
    draw_seps(n->a);
    draw_seps(n->b);
}

void refresh(void)
{
    struct winsize w;
    int y, x, n, crow = 0, ccol = 0, cur, sp, i;
    char tmp[600];
    Buf *a = &scr;

    need_redraw = 0;
    if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_row > 3 && w.ws_col > 0) {
        sr = w.ws_row; sc = w.ws_col;
    } else {
        sr = 24; sc = 80;
    }
    win_init();
    buf_save();
    if (sr * sc > gcap) {
        gcap = sr * sc;
        grid = (Cell *)xrealloc(grid, sizeof(Cell) * (size_t)gcap);
    }
    for (i = 0; i < sr * sc; i++) { grid[i].ch = ' '; grid[i].sp = -1; }
    layout(root, 0, 0, sr - 1, sc);
    if (zoomwin >= 0 && (zoomwin != curwin || !wins[zoomwin].used || nwins < 2))
        zoomwin = -1;
    if (zoomwin >= 0) {                 /* zoomed: only this window, full screen */
        Node *zn = wins[zoomwin].node;
        zn->y = 0; zn->x = 0; zn->h = sr - 1; zn->w = sc;
        render_win(zoomwin, &crow, &ccol);
    } else {
        for (i = 0; i < MAXWIN; i++)
            if (wins[i].used) render_win(i, &crow, &ccol);
        draw_seps(root);
    }

    a->n = 0;
    bs(a, "\x1b[?25l\x1b[H");
    for (y = 0; y < sr - 1; y++) {
        cur = -1;
        for (x = 0; x < sc; x++) {
            sp = grid[y * sc + x].sp;
            if (sp != cur) {
                bs(a, "\x1b[m");
                if (sp == -2 || sp == -4) bs(a, "\x1b[7m");
                else if (sp == -3) bs(a, "\x1b[7;2m");
                else if (sp >= 0 && sp < nspans) { bs(a, "\x1b["); bs(a, spans[sp].sgr); bs(a, "m"); }
                cur = sp;
            }
            bc(a, grid[y * sc + x].ch);
        }
        bs(a, "\x1b[m\r\n");
    }
    n = (int)strlen(msg);
    if (n > sc) n = sc;
    bput(a, msg, n);
    bs(a, "\x1b[K");
    if (prompting) { crow = sr - 1; ccol = n; }
    sprintf(tmp, "\x1b[%d;%dH\x1b[?25h", crow + 1, ccol + 1);
    bs(a, tmp);
    write(1, a->b, (size_t)a->n);
}
