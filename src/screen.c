/* screen.c - draws windows into a cell grid and flushes it to the tty. */
#include "core.h"

/* virtual text of one row: indexes into virts[], sorted by column */
static int vrow(int b, int y, int* out, int max) {
        int k, n = 0, i;
        for (k = 0; k < nvirts && n < max; k++) {
                if (virts[k].buf != b || virts[k].y != y) continue;
                for (i = n; i > 0 && virts[out[i - 1]].x > virts[k].x; i--)
                        out[i] = out[i - 1];
                out[i] = k;
                n++;
        }
        return n;
}

static int vx_of(Row* r, int k) {
        return virts[k].x > r->n ? r->n : virts[k].x;
}

/* cells taken by one character of virtual text (control and invalid
 * bytes are drawn as '?') */
static int vcw(int cp) {
        if (cp < 32 || cp == 127 || (cp >= 0x80 && cp < 0xA0)) return 1;
        return u8_width(cp);
}

static int vcp(int cp) /* the character actually drawn */
{
        return (cp < 32 || cp == 127 || (cp >= 0x80 && cp < 0xA0)) ? '?' : cp;
}

/* a real two-cell character (control characters are two single cells) */
static int is_wide(int cp) { return cp >= 0x300 && u8_width(cp) == 2; }

/* virtual column after a character of width w. with wrapping (tw >= 2) a
 * wide character that would not fit at the end of a row moves to the next
 * row and the last cell stays blank; tw == 0: no wrapping */
static int adv(int col, int cp, int w, int tw) {
        if (is_wide(cp)) {
                if (tw == 1) return col + 1;
                if (tw >= 2 && col % tw == tw - 1) col++;
        }
        return col + w;
}

static int vadv(int col, const char* t, int tw) {
        int j = 0, n = (int)strlen(t), l, cp;
        while (j < n) {
                l   = u8_dec(t + j, t + n, &cp);
                cp  = vcp(cp);
                col = adv(col, cp, vcw(cp), tw);
                j += l;
        }
        return col;
}

/* virtual column of byte x in the row, counting tabs, wide characters and
 * virtual text placed at or before x (the cursor sits after them). tw > 0:
 * the line wraps at tw columns. rx_of(row, row->n, ...) is the line's length.
 */
static int rx_of(Row* r, int x, int* vs, int nv, int tw) {
        int j = 0, k, rx = 0, l, cp, w;
        for (;;) {
                for (k = 0; k < nv; k++)
                        if (vx_of(r, vs[k]) == j)
                                rx = vadv(rx, virts[vs[k]].text, tw);
                if (j >= x || j >= r->n) break;
                w  = u8_cellw(r->s, r->n, j, rx, &l, &cp);
                rx = adv(rx, cp, w, tw);
                j += l;
        }
        if (j < r->n) { /* a wide char that moves to the next row: the cursor
                           goes with it */
                u8_cellw(r->s, r->n, j, rx, &l, &cp);
                rx = adv(rx, cp, 0, tw);
        }
        return rx;
}

/* screen rows a wrapped line takes; eol: the cursor may sit after its end,
 * which needs a row of its own when the text fills the last row exactly */
static int lrows(int b, Row* r, int y, int tw, int eol) {
        int vs[32], nv = vrow(b, y, vs, 32), cols = rx_of(r, r->n, vs, nv, tw),
                    nr;
        if (cols == 0) return 1;
        nr = (cols + tw - 1) / tw;
        if (eol && cols % tw == 0) nr++;
        return nr;
}

/* draw one cell; returns its grid index, -1 when off screen */
static int put_cell(int y, int x, int ch, int sp) {
        Cell* c;
        if (y < 0 || y >= sr - 1 || x < 0 || x >= sc) return -1;
        c      = &grid[y * sc + x];
        c->cp  = (unsigned)ch;
        c->cp2 = 0;
        c->sp  = (short)sp;
        c->w   = 1;
        return y * sc + x;
}

static void set_sp(int y, int x, int sp) {
        if (y < 0 || y >= sr - 1 || x < 0 || x >= sc) return;
        grid[y * sc + x].sp = (short)sp;
}

/* pen: draws characters left to right into one window line. col is the
 * virtual column. no wrap: only [pcoff, pcoff + tw) is visible, on row y.
 * wrap: virtual column c is row c / tw, column c % tw; the first skip rows
 * are not shown and at most rows rows are. */
typedef struct {
        int y, bx, pcoff, tw, col, last, wrap, skip, maxrows;
} Pen;

static int pen_loc(Pen* p, int col, int* gy, int* gx) {
        int r, x;
        if (p->wrap) {
                r = col / p->tw - p->skip;
                if (r < 0 || r >= p->maxrows) return 0;
                *gy = p->y + r;
                *gx = p->bx + col % p->tw;
                return 1;
        }
        x = col - p->pcoff;
        if (x < 0 || x >= p->tw) return 0;
        *gy = p->y;
        *gx = p->bx + x;
        return 1;
}

static void pen_init(Pen* p, int y, int bx, int tw) {
        p->y       = y;
        p->bx      = bx;
        p->pcoff   = 0;
        p->tw      = tw;
        p->col     = 0;
        p->last    = -1;
        p->wrap    = 0;
        p->skip    = 0;
        p->maxrows = 1;
}

/* a cell at the current column without moving on (end-of-line marker) */
static void pen_at(Pen* p, int cp, int sp) {
        int gy, gx;
        if (pen_loc(p, p->col, &gy, &gx)) put_cell(gy, gx, cp, sp);
}

static void pen_cell(Pen* p, int cp, int w, int sp) {
        int gy, gx, g, x;
        if (w == 0) { /* combining mark: stays on the previous cell */
                if (p->last >= 0 && !grid[p->last].cp2)
                        grid[p->last].cp2 = (unsigned)cp;
                return;
        }
        if (w == 2 && p->tw < 2) {
                cp = '?';
                w  = 1;
        }
        if (w == 1) {
                p->last = pen_loc(p, p->col, &gy, &gx)
                              ? put_cell(gy, gx, cp, sp)
                              : -1;
        } else if (p->wrap) {
                if (p->col % p->tw ==
                    p->tw - 1) { /* both halves do not fit: blank, next row */
                        pen_at(p, ' ', sp);
                        p->col++;
                }
                p->last = -1;
                if (pen_loc(p, p->col, &gy, &gx)) {
                        g = put_cell(gy, gx, cp, sp);
                        if (g >= 0) {
                                grid[g].w = 2;
                                if (put_cell(gy, gx + 1, 0, sp) >= 0)
                                        grid[g + 1].w = 0;
                        }
                        p->last = g;
                }
        } else {
                x = p->col - p->pcoff;
                if (x >= 0 && x + 1 < p->tw) {
                        g = put_cell(p->y, p->bx + x, cp, sp);
                        if (g >= 0) {
                                grid[g].w = 2;
                                if (put_cell(p->y, p->bx + x + 1, 0, sp) >= 0)
                                        grid[g + 1].w = 0;
                        }
                        p->last = g;
                } else { /* half of it would be cut: blank instead */
                        if (x == -1 && p->tw > 0)
                                put_cell(p->y, p->bx, ' ', sp);
                        else if (x >= 0 && x < p->tw)
                                put_cell(p->y, p->bx + x, ' ', sp);
                        p->last = -1;
                }
        }
        p->col += w;
}

/* one character of text in the buffer: tabs and control characters (^X)
 * are expanded here */
static void pen_char(Pen* p, int cp, int sp) {
        if (cp == '\t') {
                do pen_cell(p, ' ', 1, sp);
                while (p->col % 8);
        } else if (cp < 0) {
                return; /* handled by pen_byte */
        } else if (cp < 32 || cp == 127) {
                pen_cell(p, '^', 1, sp);
                pen_cell(p, cp == 127 ? '?' : cp + 64, 1, sp);
        } else if (cp >= 0x80 && cp < 0xA0) {
                pen_cell(p, '?', 1, sp);
        } else {
                pen_cell(p, cp, u8_width(cp), sp);
        }
}

/* an invalid byte, shown as \xNN */
static void pen_byte(Pen* p, int b, int sp) {
        static const char hx[] = "0123456789abcdef";
        pen_cell(p, '\\', 1, sp);
        pen_cell(p, 'x', 1, sp);
        pen_cell(p, hx[(b >> 4) & 15], 1, sp);
        pen_cell(p, hx[b & 15], 1, sp);
}

/* text of any kind, padded with spaces to w cells (status line) */
static void put_text(int y, int x, int w, const char* s, int sp) {
        Pen p;
        int j = 0, n = (int)strlen(s), l, cp;
        pen_init(&p, y, x, w);
        while (j < n && p.col < w) {
                l = u8_dec(s + j, s + n, &cp);
                if (cp < 0 || cp < 32 || cp == 127 || (cp >= 0x80 && cp < 0xA0))
                        pen_cell(&p, '?', 1, sp);
                else
                        pen_cell(&p, cp, u8_width(cp), sp);
                j += l;
        }
        while (p.col < w) pen_cell(&p, ' ', 1, sp);
}

static void render_win(int w, int* crow, int* ccol) {
        Win* W     = &wins[w];
        Node* n    = W->node;
        Buffer* B  = bufs[W->buf];
        int active = (w == curwin);
        int th = n->h - 1, ww = n->w, j, k, sp, nrs, rs[32], i, rx, row, h, r;
        int tw, mg, bx, nv, vs[32], vi, selrow, l, cp, ncol, wrap,
            csub = 0, skip = 0, skip_i, cur_r = 0;
        Pen pen;
        int selact = 0, sy = 0, sx = 0, ey = 0, ex = 0, t, acc;
        int *pcy, *pcx, *proff, *pcoff;
        char tmp[600];

        if (th < 1) th = 1;
        pcy   = active ? &CB->cy : &W->cy;
        pcx   = active ? &CB->cx : &W->cx;
        proff = active ? &roff : &W->roff;
        pcoff = active ? &coff : &W->coff;
        if (*pcy >= B->nrows) *pcy = B->nrows - 1;
        if (*pcy < 0) *pcy = 0;
        if (*pcx > B->rows[*pcy].n) *pcx = B->rows[*pcy].n;
        *pcx = u8_snap(B->rows[*pcy].s, B->rows[*pcy].n, *pcx);
        tw   = ww;
        mg   = 0; /* text width, left margin */
        if (B->ctext_w > 0 && B->ctext_w < ww) {
                tw = B->ctext_w;
                mg = (ww - tw) / 2;
        }
        bx     = n->x + mg;
        wrap   = B->wrap && tw >= 2;
        nv     = vrow(W->buf, *pcy, vs, 32);
        rx     = rx_of(&B->rows[*pcy], *pcx, vs, nv, wrap ? tw : 0);
        selrow = ed_select_mode_get(B->name);
        if (wrap) {
                *pcoff = 0;
                csub   = rx / tw;    /* the cursor's row inside its line */
                if (center_cursor) { /* as many rows above as below */
                        acc = csub;
                        for (k = *pcy;
                             k > 0 && acc + lrows(W->buf, &B->rows[k - 1],
                                                  k - 1, tw, 0) <=
                                          th / 2;
                             k--)
                                acc += lrows(W->buf, &B->rows[k - 1], k - 1, tw,
                                             0);
                        *proff = k;
                } else {
                        if (*proff < 0) *proff = 0;
                        if (*pcy < *proff) *proff = *pcy;
                        acc = csub + 1; /* topmost line that still shows the
                                           whole cursor line up to the cursor */
                        for (k = *pcy;
                             k > 0 && acc + lrows(W->buf, &B->rows[k - 1],
                                                  k - 1, tw, 0) <=
                                          th;
                             k--)
                                acc += lrows(W->buf, &B->rows[k - 1], k - 1, tw,
                                             0);
                        if (*proff < k) *proff = k;
                }
                if (*proff == *pcy && csub >= th)
                        skip =
                            csub - th + 1; /* one line taller than the window */
        } else {
                if (center_cursor) {
                        *proff =
                            *pcy - th / 2; /* may be < 0: blank lines above */
                } else {
                        if (*proff < 0) *proff = 0;
                        if (*pcy < *proff) *proff = *pcy;
                        if (*pcy >= *proff + th) *proff = *pcy - th + 1;
                }
                if (rx < *pcoff) *pcoff = rx;
                if (rx >= *pcoff + tw) *pcoff = rx - tw + 1;
        }
        if (active) curth = th;
        if (active && mky >= 0 && markbuf == W->buf) {
                if (mky >= B->nrows)
                        mky = -1;
                else {
                        if (mkx > B->rows[mky].n) mkx = B->rows[mky].n;
                        sy = mky;
                        sx = mkx;
                        ey = *pcy;
                        ex = *pcx;
                        if (ey < sy || (ey == sy && ex < sx)) {
                                t  = sy;
                                sy = ey;
                                ey = t;
                                t  = sx;
                                sx = ex;
                                ex = t;
                        }
                        selact = 1;
                }
        }

        row = 0;
        i   = *proff;
        while (row < th) {
                if (i < 0) {
                        row++;
                        i++;
                        continue;
                } /* blank rows above the text (center-cursor) */
                if (i >= B->nrows) {
                        put_cell(n->y + row, n->x, '~', -1);
                        row++;
                        i++;
                        continue;
                }
                for (k = 0, nrs = 0; k < nspans && nrs < 32; k++)
                        if (spans[k].buf == W->buf && spans[k].y == i)
                                rs[nrs++] = k;
                skip_i = (wrap && i == *proff) ? skip : 0;
                pen_init(&pen, n->y + row, bx, tw);
                pen.pcoff   = wrap ? 0 : *pcoff;
                pen.wrap    = wrap;
                pen.skip    = skip_i;
                pen.maxrows = th - row;
                nv          = vrow(W->buf, i, vs, 32);
                for (j = 0; j <= B->rows[i].n;) {
                        for (k = 0; k < nv;
                             k++) { /* virtual text before char j */
                                const char* vt;
                                int vj = 0, vn, vl, vc;
                                if (vx_of(&B->rows[i], vs[k]) != j) continue;
                                vi = vs[k];
                                vt = virts[vi].text;
                                vn = (int)strlen(vt);
                                while (vj < vn) {
                                        vl = u8_dec(vt + vj, vt + vn, &vc);
                                        vc = vcp(vc);
                                        pen_cell(&pen, vc, u8_width(vc),
                                                 -VIRTSP - vi);
                                        vj += vl;
                                }
                        }
                        if (j == B->rows[i].n) break;
                        l  = u8_dec(B->rows[i].s + j,
                                    B->rows[i].s + B->rows[i].n, &cp);
                        sp = -1;
                        for (k = 0; k < nrs; k++)
                                if (j >= spans[rs[k]].x0 &&
                                    j < spans[rs[k]].x1) {
                                        sp = rs[k];
                                        break;
                                }
                        if (selact && (i > sy || (i == sy && j >= sx)) &&
                            (i < ey || (i == ey && j < ex)))
                                sp = -4;
                        if (cp < 0)
                                pen_byte(&pen, (unsigned char)B->rows[i].s[j],
                                         sp);
                        else
                                pen_char(&pen, cp, sp);
                        j += l;
                }
                if (selact && i >= sy && i < ey &&
                    (i > sy || sx <= B->rows[i].n))
                        pen_at(&pen, ' ', -4); /* the selected line break */
                h = wrap ? lrows(W->buf, &B->rows[i], i, tw, i == *pcy) - skip_i
                         : 1;
                if (i == *pcy) cur_r = row + (wrap ? csub - skip_i : 0);
                if (selrow && i == *pcy) /* select mode: the whole line */
                        for (r = 0; r < h && row + r < th; r++)
                                for (j = 0; j < tw; j++)
                                        set_sp(n->y + row + r, bx + j,
                                               active ? -4 : -3);
                row += h;
                i++;
        }
        ncol = u8_col(B->rows[*pcy].s, B->rows[*pcy].n, *pcx);
        snprintf(tmp, sizeof tmp, " -- %s%s  (%d,%d)  %d lines%s%s%s%s",
                 B->name, B->dirty ? " *" : "", *pcy + 1, ncol + 1, B->nrows,
                 (active && zoomwin == w) ? "  [zoom]" : "",
                 center_cursor ? "  [center-cursor]" : "",
                 B->ctext_w ? "  [center-text]" : "",
                 B->wrap ? "  [wrap]" : "");
        if (active && prompting && hint[0])
                snprintf(tmp, sizeof tmp, " %s", hint);
        put_text(n->y + th, n->x, ww, tmp, active ? -2 : -3);
        if (active) {
                if (wrap) {
                        *crow = n->y + cur_r;
                        *ccol = bx + rx % tw;
                } else {
                        *crow = n->y + (*pcy - *proff);
                        *ccol = bx + (rx - *pcoff);
                }
        }
}

/* one buffer row with the pen: no spans, no virtual text (floats are plain) */
static void pen_line(Pen* p, Row* r, int sp) {
        int j = 0, l, cp;
        while (j < r->n) {
                l = u8_dec(r->s + j, r->s + r->n, &cp);
                if (cp < 0)
                        pen_byte(p, (unsigned char)r->s[j], sp);
                else
                        pen_char(p, cp, sp);
                j += l;
        }
}

static void draw_float(Float* f) {
        int bi = buf_by_id(f->buf_id), x0 = f->x, y0 = f->y, h = f->h, w = f->w;
        int bd = f->flags & 1, iy, ix, ih, iw, row, i, j, tl, hh, wrap;
        Buffer* b;
        Pen pen;
        const char* t;

        if (bi < 0) {
                f->used = 0;
                return;
        } /* its buffer was killed */
        b = bufs[bi];
        if (w > sc) w = sc;
        if (h > sr - 1) h = sr - 1;
        if (w < 3 || h < (bd ? 3 : 1)) return;
        if (x0 + w > sc) x0 = sc - w;
        if (x0 < 0) x0 = 0;
        if (y0 + h > sr - 1) y0 = sr - 1 - h;
        if (y0 < 0) y0 = 0;
        for (i = 0; i < h; i++)
                for (j = 0; j < w; j++) put_cell(y0 + i, x0 + j, ' ', -5);
        if (bd) {
                for (j = 1; j < w - 1; j++) {
                        put_cell(y0, x0 + j, 0x2500, -6);
                        put_cell(y0 + h - 1, x0 + j, 0x2500, -6);
                }
                for (i = 1; i < h - 1; i++) {
                        put_cell(y0 + i, x0, 0x2502, -6);
                        put_cell(y0 + i, x0 + w - 1, 0x2502, -6);
                }
                put_cell(y0, x0, 0x250C, -6);
                put_cell(y0, x0 + w - 1, 0x2510, -6);
                put_cell(y0 + h - 1, x0, 0x2514, -6);
                put_cell(y0 + h - 1, x0 + w - 1, 0x2518, -6);
                if (f->title[0]) { /* " title " in the top border */
                        pen_init(&pen, y0, x0 + 2, w - 4);
                        pen_cell(&pen, ' ', 1, -7);
                        for (t = f->title; *t && pen.col < w - 5;) {
                                int c;
                                t += u8_dec(t, t + strlen(t), &c);
                                pen_cell(&pen, c < 32 ? '?' : c,
                                         c < 0 ? 1 : u8_width(c), -7);
                        }
                        pen_cell(&pen, ' ', 1, -7);
                }
        }
        iy   = y0 + bd;
        ix   = x0 + bd;
        ih   = h - 2 * bd;
        iw   = w - 2 * bd;
        wrap = (f->flags & 4) && iw >= 2;
        if (f->top >= b->nrows) f->top = b->nrows - 1;
        if (f->top < 0) f->top = 0;
        row = 0;
        for (i = f->top; i < b->nrows && row < ih; i++) {
                pen_init(&pen, iy + row, ix, iw);
                pen.wrap    = wrap;
                pen.maxrows = ih - row;
                pen_line(&pen, &b->rows[i], -5);
                if (wrap) {
                        tl = rx_of(&b->rows[i], b->rows[i].n, NULL, 0, iw);
                        hh = tl <= 0 ? 1 : (tl + iw - 1) / iw;
                } else
                        hh = 1;
                row += hh;
        }
        if (bd && w > 4) { /* more text above / below */
                if (f->top > 0) put_cell(y0, x0 + w - 3, 0x2191, -6);
                if (i < b->nrows) put_cell(y0 + h - 1, x0 + w - 3, 0x2193, -6);
        }
}

void floats_draw(void) {
        int i;
        for (i = 0; i < MAXFLOAT; i++)
                if (floats[i].used) draw_float(&floats[i]);
}

static void draw_seps(Node* n) {
        int y;
        if (n->win >= 0) return;
        if (n->vert)
                for (y = n->y; y < n->y + n->h; y++)
                        put_cell(y, n->a->x + n->a->w, '|', -2);
        draw_seps(n->a);
        draw_seps(n->b);
}

void refresh(void) {
        struct winsize w;
        int y, x, n, crow = 0, ccol = 0, cur, sp, i, cols, j, l, cp, cw;
        char tmp[600], enc[4];
        Buf* a = &scr;

        need_redraw = 0;
        if (daemon_mode ? nclients == 0 : tout < 0)
                return; /* daemon with no client attached */
        if (!daemon_mode) {
                if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_row > 3 &&
                    w.ws_col > 0) {
                        sr = w.ws_row;
                        sc = w.ws_col;
                } else {
                        sr = 24;
                        sc = 80;
                }
        }
        win_init();
        buf_save();
        if (sr * sc > gcap) {
                gcap = sr * sc;
                grid = (Cell*)xrealloc(grid, sizeof(Cell) * (size_t)gcap);
        }
        for (i = 0; i < sr * sc; i++) {
                grid[i].cp  = ' ';
                grid[i].cp2 = 0;
                grid[i].sp  = -1;
                grid[i].w   = 1;
        }
        layout(root, 0, 0, sr - 1, sc);
        if (zoomwin >= 0 &&
            (zoomwin != curwin || !wins[zoomwin].used || nwins < 2))
                zoomwin = -1;
        if (zoomwin >= 0) { /* zoomed: only this window, full screen */
                Node* zn = wins[zoomwin].node;
                zn->y    = 0;
                zn->x    = 0;
                zn->h    = sr - 1;
                zn->w    = sc;
                render_win(zoomwin, &crow, &ccol);
        } else {
                for (i = 0; i < MAXWIN; i++)
                        if (wins[i].used) render_win(i, &crow, &ccol);
                draw_seps(root);
        }
        cursor_row = crow; /* floats are placed relative to the cursor */
        cursor_col = ccol;
        floats_draw();

        a->n = 0;
        bs(a, "\x1b[?25l");
        if (clear_all) {
                bs(a, "\x1b[2J");
                clear_all = 0;
        }
        bs(a, "\x1b[H");
        for (y = 0; y < sr - 1; y++) {
                cur = -1;
                for (x = 0; x < sc; x++) {
                        if (grid[y * sc + x].w == 0)
                                continue; /* right half of a wide char */
                        sp = grid[y * sc + x].sp;
                        if (sp != cur) {
                                bs(a, "\x1b[m");
                                if (sp == -2 || sp == -4)
                                        bs(a, "\x1b[7m");
                                else if (sp == -3)
                                        bs(a, "\x1b[7;2m");
                                else if (sp == -5)
                                        bs(a, "\x1b[48;5;236;38;5;252m"); /* floating
                                                                             window:
                                                                             body,
                                                                             border,
                                                                             title
                                                                           */
                                else if (sp == -6)
                                        bs(a, "\x1b[48;5;236;38;5;110m");
                                else if (sp == -7)
                                        bs(a, "\x1b[48;5;236;1;38;5;255m");
                                else if (sp <= -VIRTSP &&
                                         -sp - VIRTSP < nvirts) {
                                        bs(a, "\x1b[");
                                        bs(a, virts[-sp - VIRTSP].sgr);
                                        bs(a, "m");
                                } else if (sp >= 0 && sp < nspans) {
                                        bs(a, "\x1b[");
                                        bs(a, spans[sp].sgr);
                                        bs(a, "m");
                                }
                                cur = sp;
                        }
                        n = u8_enc((int)grid[y * sc + x].cp, enc);
                        bput(a, enc, n ? n : 1);
                        if (!n) a->b[a->n - 1] = ' ';
                        if (grid[y * sc + x].cp2 &&
                            (n = u8_enc((int)grid[y * sc + x].cp2, enc)) > 0)
                                bput(a, enc, n);
                }
                bs(a, "\x1b[m\r\n");
        }
        cols = 0; /* message line: cut to the screen, no raw junk */
        for (j = 0; msg[j];) {
                l = u8_dec(msg + j, msg + strlen(msg), &cp);
                if (cp < 0 || cp < 32 || cp == 127 ||
                    (cp >= 0x80 && cp < 0xA0)) {
                        cp = '?';
                        cw = 1;
                } else
                        cw = u8_width(cp);
                if (cols + cw > sc) break;
                if (cp == '?' && msg[j] != '?')
                        bc(a, '?');
                else
                        bput(a, msg + j, l);
                cols += cw;
                j += l;
        }
        bs(a, "\x1b[K");
        if (prompting) {
                crow = sr - 1;
                ccol = cols;
        }
        sprintf(tmp, "\x1b[%d;%dH\x1b[?25h", crow + 1, ccol + 1);
        bs(a, tmp);
        if (daemon_mode)
                bcast(a->b, a->n);
        else
                wr_all(tout, a->b, a->n);
}
