/* main.c - emc core. buffer, screen, keys, libtcc JIT, script API. C89.
 * every command lives in scripts under EMC_DIR (entrypoint.c loads them). */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <termios.h>
#include <dirent.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <libtcc.h>

#ifndef EMC_DIR
#define EMC_DIR "/usr/local/share/emc"
#endif
#ifdef TCC_RELOCATE_AUTO
#define TCC_RELOC(s) tcc_relocate((s), TCC_RELOCATE_AUTO)
#else
#define TCC_RELOC(s) tcc_relocate((s))
#endif

#define C(k) ((k) & 31)
#define M(k) (256 + (k))

typedef struct { char *s; int n; } Row;
typedef struct { char *b; int n, cap; } Buf;
typedef struct { int key; void (*fn)(void); } Bind;
typedef struct { int key, base; } Prefix;
typedef struct { char name[64], fname[256]; Row *rows; int nrows, cx, cy, roff, coff, dirty; } Buffer;
typedef struct { char name[48]; void (*fn)(void); } Cmd;
typedef struct { int buf, tag, y, x0, x1; char sgr[16]; } Span;
typedef struct { int fd; void (*fn)(int); } Watch;
typedef struct Node Node;
struct Node { Node *a, *b, *par; int vert, win, y, x, h, w; };
typedef struct { int used, buf, cx, cy, roff, coff; Node *node; } Win;
typedef struct { unsigned char ch; short sp; } Cell;
typedef struct { char buf[64]; int key; void (*fn)(void); } BBind;

#define MAXBUF 64
#define MAXCMD 512
#define MAXCAND 256
#define MAXSPAN 4096
#define MAXWIN 16
#define MAXBB 64

static Row *rows;
static int nrows, cx, cy, roff, coff, sr = 24, sc = 80;
static int dirty, prompting, curkey, prevkey, targc;
static char fname[256], msg[512], curfile[512];
static char **targv;
static Buf scr;
static Bind binds[256];
static Prefix prefixes[8];
static int nbinds, nprefixes;
static Buffer *bufs[MAXBUF];
static int nbufs, curbuf = -1, prevbuf = -1;
static Cmd cmds[MAXCMD];
static int ncmds;
static struct termios orig;
static int raw_flag;
static char hint[512];
static char cand[MAXCAND][256];
static int ncand;
static const char *ctext;
static Span *spans;
static int nspans, capspans, modcount, need_redraw;
static Watch watches[8];
static void (*idles[8])(void);
static int nwatch, nidle;
static Win wins[MAXWIN];
static Node *root;
static int nwins, curwin, curth = 22;
static Cell *grid;
static int gcap;
static BBind bbinds[MAXBB];
static int nbb;
#define SELKEY 3000                     /* shifted arrows: SELKEY + plain key */
static int markbuf = -1, mky = -1, mkx, shiftmark;
static int centermode, zoomwin = -1;

static void refresh(void);

/* ---------- util ---------- */

static void raw_off(void)
{
    if (raw_flag) {
        raw_flag = 0;
        tcsetattr(0, TCSAFLUSH, &orig);
        write(1, "\x1b[?1049l", 8);
    }
}

static void die(const char *m)
{
    raw_off();
    fprintf(stderr, "emc: %s\n", m);
    exit(1);
}

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) die("out of memory");
    return p;
}

static char *sdup(const char *s, int n)
{
    char *p = (char *)xrealloc(NULL, (size_t)n + 1);
    if (n) memcpy(p, s, (size_t)n);
    p[n] = 0;
    return p;
}

static void bput(Buf *a, const char *s, int n)
{
    if (a->n + n > a->cap) {
        a->cap = (a->n + n) * 2 + 64;
        a->b = (char *)xrealloc(a->b, (size_t)a->cap);
    }
    if (n) memcpy(a->b + a->n, s, (size_t)n);
    a->n += n;
}

static void bs(Buf *a, const char *s) { bput(a, s, (int)strlen(s)); }
static void bc(Buf *a, int c) { char ch = (char)c; bput(a, &ch, 1); }

static void setmsg(const char *s)
{
    strncpy(msg, s, sizeof msg - 1);
    msg[sizeof msg - 1] = 0;
    need_redraw = 1;
}

static char *read_all(const char *path)
{
    FILE *fp = fopen(path, "r");
    Buf b;
    int c;
    if (!fp) return NULL;
    b.b = NULL; b.n = 0; b.cap = 0;
    while ((c = fgetc(fp)) != EOF) bc(&b, c);
    bc(&b, 0);
    fclose(fp);
    return b.b;
}

/* ---------- buffer ---------- */

static void row_insert(int at, const char *s, int n)
{
    Row r;
    r.s = sdup(s, n);
    r.n = n;
    rows = (Row *)xrealloc(rows, sizeof(Row) * (size_t)(nrows + 1));
    memmove(&rows[at + 1], &rows[at], sizeof(Row) * (size_t)(nrows - at));
    rows[at] = r;
    nrows++;
}

static void row_free(int at)
{
    free(rows[at].s);
    memmove(&rows[at], &rows[at + 1], sizeof(Row) * (size_t)(nrows - at - 1));
    nrows--;
}

static void insert_char(int c)
{
    Row *r = &rows[cy];
    r->s = (char *)xrealloc(r->s, (size_t)r->n + 2);
    memmove(r->s + cx + 1, r->s + cx, (size_t)(r->n - cx + 1));
    r->s[cx] = (char)c;
    r->n++;
    cx++;
    dirty = 1;
    modcount++;
    need_redraw = 1;
}

static void insert_nl(void)
{
    Row *r = &rows[cy];
    row_insert(cy + 1, r->s + cx, r->n - cx);
    r = &rows[cy];
    r->n = cx;
    r->s[cx] = 0;
    cy++;
    cx = 0;
    dirty = 1;
    modcount++;
    need_redraw = 1;
}

static void del_char(void)
{
    Row *r = &rows[cy];
    Row *q;
    if (cx < r->n) {
        memmove(r->s + cx, r->s + cx + 1, (size_t)(r->n - cx));
        r->n--;
        dirty = 1;
    modcount++;
    need_redraw = 1;
    } else if (cy < nrows - 1) {
        q = &rows[cy + 1];
        r->s = (char *)xrealloc(r->s, (size_t)(r->n + q->n + 1));
        memcpy(r->s + r->n, q->s, (size_t)q->n + 1);
        r->n += q->n;
        row_free(cy + 1);
        dirty = 1;
    modcount++;
    need_redraw = 1;
    }
}

/* ---------- buffers ----------
 * rows/cx/cy/... above are the working state of the current buffer;
 * switching saves them into bufs[cur] and loads the target. */

static void buf_save(void)
{
    Buffer *b;
    if (curbuf < 0) return;
    b = bufs[curbuf];
    b->rows = rows; b->nrows = nrows; b->cx = cx; b->cy = cy;
    b->roff = roff; b->coff = coff; b->dirty = dirty;
    strcpy(b->fname, fname);
}

static void buf_load(int i)
{
    Buffer *b = bufs[i];
    rows = b->rows; nrows = b->nrows; cx = b->cx; cy = b->cy;
    roff = b->roff; coff = b->coff; dirty = b->dirty;
    strcpy(fname, b->fname);
    curbuf = i;
}

static int buf_find(const char *name)
{
    int i;
    for (i = 0; i < nbufs; i++)
        if (!strncmp(bufs[i]->name, name, sizeof bufs[i]->name - 1)) return i;
    return -1;
}

static int buf_new(const char *name)
{
    Buffer *b;
    int i = buf_find(name);
    if (i >= 0) return i;
    if (nbufs >= MAXBUF) return -1;
    b = (Buffer *)xrealloc(NULL, sizeof *b);
    memset(b, 0, sizeof *b);
    strncpy(b->name, name, sizeof b->name - 1);
    b->rows = (Row *)xrealloc(NULL, sizeof(Row));
    b->rows[0].s = sdup("", 0);
    b->rows[0].n = 0;
    b->nrows = 1;
    bufs[nbufs] = b;
    return nbufs++;
}

/* ---------- terminal ---------- */

static void on_sig(int s)
{
    (void)s;
    raw_off();
    _exit(1);
}

static void raw_on(void)
{
    struct termios t;
    if (tcgetattr(0, &orig) == -1) die("not a tty");
    t = orig;
    t.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    t.c_oflag &= ~(OPOST);
    t.c_cflag |= CS8;
    t.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 1;
    tcsetattr(0, TCSAFLUSH, &t);
    write(1, "\x1b[?1049h", 8);
    raw_flag = 1;
    atexit(raw_off);
    signal(SIGSEGV, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGHUP, on_sig);
}

static int rdt(void)
{
    unsigned char c;
    int r = (int)read(0, &c, 1);
    return r == 1 ? (int)c : -1;
}

/* one event round: waits <=100ms on stdin + watched fds. returns a key,
 * or -1 after servicing watchers / idle hooks (never while prompting). */
static int pump(void)
{
    struct pollfd p[9];
    int fds[8], i, k, n, c, nw = nwatch;

    p[0].fd = 0; p[0].events = POLLIN; p[0].revents = 0;
    for (i = 0; i < nw; i++) {
        fds[i] = watches[i].fd;
        p[i + 1].fd = fds[i]; p[i + 1].events = POLLIN; p[i + 1].revents = 0;
    }
    n = poll(p, (nfds_t)(nw + 1), 100);
    if (!prompting && n > 0) {
        for (i = 0; i < nw; i++) {
            if (!(p[i + 1].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            for (k = 0; k < nwatch; k++)
                if (watches[k].fd == fds[i]) { watches[k].fn(fds[i]); break; }
        }
    }
    if (n > 0 && (p[0].revents & (POLLIN | POLLHUP))) {
        c = rdt();
        if (c >= 0) return c;
    }
    if (!prompting && n == 0)
        for (i = 0; i < nidle; i++) idles[i]();
    if (!prompting && need_redraw) refresh();
    return -1;
}

static int rd(void)
{
    int c;
    while ((c = pump()) < 0)
        ;
    return c;
}

/* arrows/home/end/del/pgup/pgdn are mapped to their emacs keys */
static int read_key(void)
{
    int c = rd(), d, e, f;
    if (c != 27) return c;
    d = rdt();
    if (d < 0) return 27;
    if (d == '[') {
        e = rdt();
        if (e >= '0' && e <= '9') {
            f = rdt();
            if (f == ';') {             /* modified arrows: ESC [ 1 ; mod X */
                f = rdt();
                d = rdt();
                switch (d) {
                case 'A': e = C('p'); break;
                case 'B': e = C('n'); break;
                case 'C': e = C('f'); break;
                case 'D': e = C('b'); break;
                case 'H': e = C('a'); break;
                case 'F': e = C('e'); break;
                default: return 27;
                }
                return f == '2' ? SELKEY + e : e;
            }
            if (f == '~') {
                switch (e) {
                case '3': return C('d');
                case '5': return M('v');
                case '6': return C('v');
                case '1': case '7': return C('a');
                case '4': case '8': return C('e');
                }
            }
            return 27;
        }
        switch (e) {
        case 'A': return C('p');
        case 'B': return C('n');
        case 'C': return C('f');
        case 'D': return C('b');
        case 'H': return C('a');
        case 'F': return C('e');
        }
        return 27;
    }
    if (d == 'O') {
        e = rdt();
        if (e == 'H') return C('a');
        if (e == 'F') return C('e');
        return 27;
    }
    return 256 + d;
}

/* ---------- screen ---------- */

static int rx_of(Row *r, int x)
{
    int j, rx = 0;
    for (j = 0; j < x && j < r->n; j++) {
        if (r->s[j] == '\t') rx += 8 - (rx % 8);
        else rx++;
    }
    return rx;
}

/* ---------- windows ---------- */

static Node *node_new(Node *par, int win)
{
    Node *n = (Node *)xrealloc(NULL, sizeof *n);
    memset(n, 0, sizeof *n);
    n->par = par;
    n->win = win;
    return n;
}

static void win_init(void)
{
    if (root) return;
    memset(wins, 0, sizeof wins);
    root = node_new(NULL, 0);
    wins[0].used = 1;
    wins[0].buf = curbuf;
    wins[0].node = root;
    nwins = 1;
    curwin = 0;
}

static void layout(Node *n, int y, int x, int h, int w)
{
    int h1, w1;
    n->y = y; n->x = x; n->h = h; n->w = w;
    if (n->win >= 0) return;
    if (!n->vert) {
        h1 = h / 2;
        layout(n->a, y, x, h1, w);
        layout(n->b, y + h1, x, h - h1, w);
    } else {
        w1 = (w - 1) / 2;
        layout(n->a, y, x, h, w1);
        layout(n->b, y, x + w1 + 1, h, w - w1 - 1);
    }
}

static void leaves(Node *n, int *out, int *cnt)
{
    if (n->win >= 0) { out[(*cnt)++] = n->win; return; }
    leaves(n->a, out, cnt);
    leaves(n->b, out, cnt);
}

static void win_activate(int w)
{
    Win *W;
    if (w < 0 || w >= MAXWIN || !wins[w].used) return;
    wins[curwin].cx = cx; wins[curwin].cy = cy;
    wins[curwin].roff = roff; wins[curwin].coff = coff;
    wins[curwin].buf = curbuf;
    if (w == curwin) return;
    buf_save();
    W = &wins[w];
    curwin = w;
    if (W->buf != curbuf) { prevbuf = curbuf; buf_load(W->buf); }
    cy = W->cy; cx = W->cx; roff = W->roff; coff = W->coff;
    if (cy >= nrows) cy = nrows - 1;
    if (cy < 0) cy = 0;
    if (cx > rows[cy].n) cx = rows[cy].n;
    need_redraw = 1;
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

static void refresh(void)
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

/* ---------- JIT ---------- */

static const char *hdr = "#include \"emc.h\"\n#line 1\n";

static void errf(void *o, const char *m)
{
    (void)o;
    snprintf(msg, sizeof msg, "%s: %s", curfile, m);
}

#define EXPORT(f) tcc_add_symbol(s, #f, (void *)f)

int ed_load(const char *name);
int ed_eval(const char *code);

/* script API, exported to JIT code */
int ed_x(void) { return cx; }
int ed_y(void) { return cy; }
int ed_lines(void) { return nrows; }
int ed_rows(void) { return curth; }
const char *ed_line(int y) { return (y >= 0 && y < nrows) ? rows[y].s : ""; }
const char *ed_file(void) { return fname; }
void ed_setfile(const char *f) { strncpy(fname, f, sizeof fname - 1); fname[sizeof fname - 1] = 0; }
void ed_msg(const char *s) { setmsg(s); }
int ed_modified(void) { return dirty; }
void ed_set_modified(int m) { dirty = m; }
void ed_recenter(void) { roff = cy - curth / 2; if (roff < 0) roff = 0; need_redraw = 1; }
int ed_prevkey(void) { return prevkey; }
int ed_argc(void) { return targc; }
const char *ed_argv(int i) { return (i >= 0 && i < targc) ? targv[i] : ""; }
void ed_quit(void) { exit(0); }

void ed_insert(const char *s)
{
    for (; *s; s++) {
        if (*s == '\n') insert_nl();
        else insert_char((unsigned char)*s);
    }
}

void ed_goto(int y, int x)
{
    if (y < 0) y = 0;
    if (y >= nrows) y = nrows - 1;
    need_redraw = 1;
    cy = y;
    if (x < 0) x = 0;
    if (x > rows[cy].n) x = rows[cy].n;
    cx = x;
}

void ed_delete(int n)
{
    while (n-- > 0) del_char();
}

void ed_clear(void)
{
    while (nrows > 0) row_free(nrows - 1);
    row_insert(0, "", 0);
    cx = cy = roff = coff = 0;
    dirty = 0;
    modcount++;
    need_redraw = 1;
}

void ed_bind(int key, void (*fn)(void))
{
    int i;
    for (i = 0; i < nbinds; i++)
        if (binds[i].key == key) { binds[i].fn = fn; return; }
    if (nbinds < (int)(sizeof binds / sizeof binds[0])) {
        binds[nbinds].key = key;
        binds[nbinds].fn = fn;
        nbinds++;
    }
}

void ed_prefix(int key, int base)
{
    int i;
    for (i = 0; i < nprefixes; i++)
        if (prefixes[i].key == key) { prefixes[i].base = base; return; }
    if (nprefixes < (int)(sizeof prefixes / sizeof prefixes[0])) {
        prefixes[nprefixes].key = key;
        prefixes[nprefixes].base = base;
        nprefixes++;
    }
}

int ed_buf_switch(const char *name)
{
    int i = buf_new(name);
    if (i < 0) { setmsg("too many buffers"); return 0; }
    if (i == curbuf) return 1;
    buf_save();
    prevbuf = curbuf;
    buf_load(i);
    if (root) wins[curwin].buf = curbuf;
    need_redraw = 1;
    return 1;
}

int ed_buf_exists(const char *name) { return buf_find(name) >= 0; }
int ed_buf_count(void) { return nbufs; }
const char *ed_buf_cur(void) { return bufs[curbuf]->name; }
const char *ed_buf_prev(void) { return prevbuf >= 0 ? bufs[prevbuf]->name : ""; }
const char *ed_buf_name(int i) { return (i >= 0 && i < nbufs) ? bufs[i]->name : ""; }

const char *ed_buf_file(int i)
{
    if (i < 0 || i >= nbufs) return "";
    return i == curbuf ? fname : bufs[i]->fname;
}

int ed_buf_modified(int i)
{
    if (i < 0 || i >= nbufs) return 0;
    return i == curbuf ? dirty : bufs[i]->dirty;
}

int ed_buf_kill(const char *name)
{
    int i = buf_find(name), t, j;
    Buffer *b;
    if (i < 0 || nbufs < 2) return 0;
    if (i == curbuf) {
        t = (prevbuf >= 0 && prevbuf != i) ? prevbuf : (i == 0 ? 1 : 0);
        buf_save();
        buf_load(t);
    }
    b = bufs[i];
    for (j = 0; j < b->nrows; j++) free(b->rows[j].s);
    free(b->rows);
    free(b);
    memmove(&bufs[i], &bufs[i + 1], sizeof(Buffer *) * (size_t)(nbufs - i - 1));
    nbufs--;
    if (curbuf > i) curbuf--;
    for (j = 0, t = 0; j < nspans; j++) {
        if (spans[j].buf == i) continue;
        spans[t] = spans[j];
        if (spans[t].buf > i) spans[t].buf--;
        t++;
    }
    nspans = t;
    for (j = 0; j < MAXWIN; j++) {
        if (!wins[j].used) continue;
        if (wins[j].buf == i) { wins[j].buf = curbuf; wins[j].cx = wins[j].cy = wins[j].roff = wins[j].coff = 0; }
        else if (wins[j].buf > i) wins[j].buf--;
    }
    if (prevbuf == i) prevbuf = -1;
    else if (prevbuf > i) prevbuf--;
    if (markbuf == i) mky = -1;
    else if (markbuf > i) markbuf--;
    return 1;
}

void ed_defun(const char *name, void (*fn)(void))
{
    int i;
    for (i = 0; i < ncmds; i++)
        if (!strcmp(cmds[i].name, name)) { cmds[i].fn = fn; return; }
    if (ncmds < MAXCMD) {
        strncpy(cmds[ncmds].name, name, sizeof cmds[0].name - 1);
        cmds[ncmds].fn = fn;
        ncmds++;
    }
}

int ed_call(const char *name)
{
    int i;
    for (i = 0; i < ncmds; i++)
        if (!strcmp(cmds[i].name, name)) { cmds[i].fn(); return 1; }
    return 0;
}

int ed_cmd_count(void) { return ncmds; }
const char *ed_cmd_name(int i) { return (i >= 0 && i < ncmds) ? cmds[i].name : ""; }


/* ---------- window API ---------- */

int ed_win_count(void) { win_init(); return nwins; }

int ed_split(int vertical)
{
    Node *n, *na, *nb;
    int k;
    win_init();
    zoomwin = -1;
    layout(root, 0, 0, sr - 1, sc);     /* sizes may be stale between redraws */
    n = wins[curwin].node;
    if (vertical ? n->w < 21 : n->h < 6) { setmsg("window too small"); return 0; }
    for (k = 0; k < MAXWIN && wins[k].used; k++)
        ;
    if (k == MAXWIN) { setmsg("too many windows"); return 0; }
    wins[curwin].cx = cx; wins[curwin].cy = cy;
    wins[curwin].roff = roff; wins[curwin].coff = coff; wins[curwin].buf = curbuf;
    wins[k] = wins[curwin];
    na = node_new(n, curwin);
    nb = node_new(n, k);
    n->a = na; n->b = nb; n->win = -1; n->vert = vertical;
    wins[curwin].node = na;
    wins[k].node = nb;
    nwins++;
    need_redraw = 1;
    return 1;
}

void ed_win_next(void)
{
    int o[MAXWIN], c = 0, i;
    win_init();
    leaves(root, o, &c);
    for (i = 0; i < c && o[i] != curwin; i++)
        ;
    win_activate(o[(i + 1) % c]);
}

int ed_win_close(void)
{
    Node *leaf, *par, *sib;
    int o[MAXWIN], c = 0, dead;
    win_init();
    if (nwins < 2) { setmsg("only one window"); return 0; }
    leaf = wins[curwin].node;
    par = leaf->par;
    sib = (par->a == leaf) ? par->b : par->a;
    dead = curwin;
    if (sib->win >= 0) {
        par->win = sib->win; par->a = par->b = NULL;
        wins[par->win].node = par;
    } else {
        par->win = -1; par->vert = sib->vert;
        par->a = sib->a; par->b = sib->b;
        par->a->par = par; par->b->par = par;
    }
    free(sib);
    free(leaf);
    wins[dead].used = 0;
    nwins--;
    leaves(par, o, &c);
    curwin = o[0];
    {   /* load the new active window (its buffer may differ) */
        Win *W = &wins[curwin];
        buf_save();
        if (W->buf != curbuf) { prevbuf = curbuf; buf_load(W->buf); }
        cy = W->cy; cx = W->cx; roff = W->roff; coff = W->coff;
        if (cy >= nrows) cy = nrows - 1;
        if (cx > rows[cy].n) cx = rows[cy].n;
    }
    need_redraw = 1;
    return 1;
}

static void node_free(Node *n)
{
    if (!n) return;
    node_free(n->a);
    node_free(n->b);
    free(n);
}

void ed_win_only(void)
{
    int i;
    win_init();
    zoomwin = -1;
    wins[curwin].cx = cx; wins[curwin].cy = cy;
    wins[curwin].roff = roff; wins[curwin].coff = coff;
    node_free(root);
    root = node_new(NULL, curwin);
    for (i = 0; i < MAXWIN; i++)
        if (i != curwin) wins[i].used = 0;
    wins[curwin].node = root;
    nwins = 1;
    need_redraw = 1;
}

/* show a buffer in another window (splitting if needed); focus stays */
void ed_show(const char *name)
{
    int i = buf_new(name), k;
    if (i < 0) return;
    win_init();
    zoomwin = -1;
    if (nwins < 2 && !ed_split(0)) return;
    for (k = 0; k < MAXWIN; k++)
        if (wins[k].used && k != curwin) break;
    wins[k].buf = i;
    wins[k].cx = wins[k].cy = wins[k].roff = wins[k].coff = 0;
    need_redraw = 1;
}

/* ---------- selection / zoom / center API ---------- */

/* the mark is one global position; the selection is mark..cursor, shown
 * in reverse video in the active window while the mark is set. */
void ed_mark_set(void) { markbuf = curbuf; mky = cy; mkx = cx; shiftmark = 0; need_redraw = 1; }
void ed_mark_clear(void) { mky = -1; shiftmark = 0; need_redraw = 1; }
int ed_mark_y(void) { return (mky >= 0 && markbuf == curbuf && mky < nrows) ? mky : -1; }
int ed_mark_x(void) { return mkx; }

int ed_zoom_get(void) { return zoomwin >= 0; }

void ed_zoom_set(int on)
{
    win_init();
    if (on && nwins < 2) { setmsg("only one window"); return; }
    zoomwin = on ? curwin : -1;
    need_redraw = 1;
}

int ed_center_get(void) { return centermode; }

void ed_center_set(int on)
{
    centermode = on != 0;
    if (!centermode && roff < 0) roff = 0;
    need_redraw = 1;
}

/* ---------- text / buffer API for scripts ---------- */

int ed_modcount(void) { return modcount; }
int ed_line_len(int y) { return (y >= 0 && y < nrows) ? rows[y].n : 0; }

static void clamp_pos(int *y, int *x)
{
    if (*y < 0) { *y = 0; *x = 0; }
    if (*y >= nrows) { *y = nrows - 1; *x = rows[*y].n; }
    if (*x < 0) *x = 0;
    if (*x > rows[*y].n) *x = rows[*y].n;
}

static void order_pos(int *y0, int *x0, int *y1, int *x1)
{
    int t;
    clamp_pos(y0, x0);
    clamp_pos(y1, x1);
    if (*y1 < *y0 || (*y1 == *y0 && *x1 < *x0)) {
        t = *y0; *y0 = *y1; *y1 = t;
        t = *x0; *x0 = *x1; *x1 = t;
    }
}

char *ed_text(void)
{
    Buf b;
    int y;
    b.b = NULL; b.n = 0; b.cap = 0;
    for (y = 0; y < nrows; y++) {
        bput(&b, rows[y].s, rows[y].n);
        bc(&b, '\n');
    }
    bc(&b, 0);
    return b.b;
}

char *ed_range(int y0, int x0, int y1, int x1)
{
    Buf b;
    int y, s0, e0;
    order_pos(&y0, &x0, &y1, &x1);
    b.b = NULL; b.n = 0; b.cap = 0;
    for (y = y0; y <= y1; y++) {
        s0 = (y == y0) ? x0 : 0;
        e0 = (y == y1) ? x1 : rows[y].n;
        if (e0 > s0) bput(&b, rows[y].s + s0, e0 - s0);
        if (y < y1) bc(&b, '\n');
    }
    bc(&b, 0);
    return b.b;
}

/* replace [y0,x0)..[y1,x1) with s; cursor ends after the inserted text */
void ed_replace(int y0, int x0, int y1, int x1, const char *s)
{
    int n, y;
    order_pos(&y0, &x0, &y1, &x1);
    if (y0 == y1) n = x1 - x0;
    else {
        n = rows[y0].n - x0 + 1 + x1;
        for (y = y0 + 1; y < y1; y++) n += rows[y].n + 1;
    }
    cy = y0; cx = x0;
    while (n-- > 0) del_char();
    ed_insert(s);
}

void ed_hl_add(int tag, int y, int x0, int x1, const char *sgr)
{
    Span *p;
    if (x1 <= x0 || nspans >= MAXSPAN) return;
    if (nspans == capspans) {
        capspans = capspans ? capspans * 2 : 64;
        spans = (Span *)xrealloc(spans, sizeof(Span) * (size_t)capspans);
    }
    p = &spans[nspans++];
    p->buf = curbuf; p->tag = tag; p->y = y; p->x0 = x0; p->x1 = x1;
    strncpy(p->sgr, sgr ? sgr : "7", sizeof p->sgr - 1);
    p->sgr[sizeof p->sgr - 1] = 0;
    need_redraw = 1;
}

void ed_hl_clear(int tag)
{
    int i, t = 0;
    for (i = 0; i < nspans; i++) {
        if (spans[i].buf == curbuf && (tag < 0 || spans[i].tag == tag)) continue;
        spans[t++] = spans[i];
    }
    nspans = t;
    need_redraw = 1;
}

void ed_watch(int fd, void (*fn)(int))
{
    int i;
    for (i = 0; i < nwatch; i++)
        if (watches[i].fd == fd) { watches[i].fn = fn; return; }
    if (nwatch < 8) { watches[nwatch].fd = fd; watches[nwatch].fn = fn; nwatch++; }
}

void ed_unwatch(int fd)
{
    int i;
    for (i = 0; i < nwatch; i++)
        if (watches[i].fd == fd) {
            memmove(&watches[i], &watches[i + 1], sizeof(Watch) * (size_t)(nwatch - i - 1));
            nwatch--;
            return;
        }
}

void ed_idle(void (*fn)(void))
{
    int i;
    for (i = 0; i < nidle; i++)
        if (idles[i] == fn) return;
    if (nidle < 8) idles[nidle++] = fn;
}

/* buffer-local key binding: only active while that buffer is current */
void ed_bind_buf(const char *buf, int key, void (*fn)(void))
{
    int i;
    for (i = 0; i < nbb; i++)
        if (bbinds[i].key == key && !strcmp(bbinds[i].buf, buf)) { bbinds[i].fn = fn; return; }
    if (nbb >= MAXBB) return;
    strncpy(bbinds[nbb].buf, buf, sizeof bbinds[0].buf - 1);
    bbinds[nbb].key = key;
    bbinds[nbb].fn = fn;
    nbb++;
}

/* append text to the end of any buffer (created if missing) without
 * switching to it. views whose cursor sat at the end follow the output. */
void ed_buf_append(const char *name, const char *text)
{
    int i = buf_new(name), c = curbuf, w, follow, od;
    if (i < 0) return;
    win_init();
    buf_save();
    buf_load(i);
    od = dirty;
    follow = (cy == nrows - 1 && cx == rows[cy].n);
    {
        int oy = cy, ox = cx;
        for (w = 0; w < MAXWIN; w++)
            if (wins[w].used && w != curwin && wins[w].buf == i &&
                wins[w].cy >= nrows - 1)
                wins[w].cy = 1 << 30;     /* snap to end below */
        cy = nrows - 1;
        cx = rows[cy].n;
        ed_insert(text);
        if (!follow) { cy = oy; cx = ox; }
    }
    dirty = od;
    for (w = 0; w < MAXWIN; w++)
        if (wins[w].used && w != curwin && wins[w].buf == i && wins[w].cy == (1 << 30)) {
            wins[w].cy = nrows - 1;
            wins[w].cx = rows[nrows - 1].n;
        }
    buf_save();
    buf_load(c);
    need_redraw = 1;
}

/* replace the whole content of a buffer (created if missing) */
void ed_buf_set(const char *name, const char *text)
{
    int i = buf_new(name), c = curbuf, w;
    if (i < 0) return;
    win_init();
    buf_save();
    buf_load(i);
    ed_clear();
    ed_insert(text);
    cx = cy = roff = coff = 0;
    dirty = 0;
    buf_save();
    buf_load(c);
    for (w = 0; w < MAXWIN; w++)
        if (wins[w].used && w != curwin && wins[w].buf == i)
            wins[w].cx = wins[w].cy = wins[w].roff = wins[w].coff = 0;
    need_redraw = 1;
}

static int same_file(const char *a, const char *b)
{
    char ra[4096], rb[4096];
    if (!strcmp(a, b)) return 1;
    return realpath(a, ra) && realpath(b, rb) && !strcmp(ra, rb);
}

static int cmp_name(const void *a, const void *b)
{
    return strcmp(*(char * const *)a, *(char * const *)b);
}

/* fill the current buffer with the names in dir (dir ends with '/');
 * sub-directories get a trailing '/'. sorted, ".." included. */
static void dir_fill(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    struct stat st;
    char path[4200], **v = NULL;
    int n = 0, i, l;

    if (!d) { setmsg("cannot read directory"); return; }
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".")) continue;
        snprintf(path, sizeof path, "%s%s", dir, e->d_name);
        l = (int)strlen(e->d_name);
        v = (char **)xrealloc(v, sizeof(char *) * (size_t)(n + 1));
        v[n] = sdup(e->d_name, l + 1);
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) { v[n][l] = '/'; v[n][l + 1] = 0; }
        n++;
    }
    closedir(d);
    qsort(v, (size_t)n, sizeof(char *), cmp_name);
    ed_clear();
    for (i = 0; i < n; i++) {
        if (i) ed_insert("\n");
        ed_insert(v[i]);
        free(v[i]);
    }
    free(v);
    ed_goto(0, 0);
    dirty = 0;
}

/* open a file in a buffer (reusing one that already has it).
 * a directory opens a buffer listing its filenames, one per line. */
int ed_find_file(const char *in)
{
    char full[512], name[64], real[4096], tmp[4096];
    const char *f = in, *base, *h, *bf;
    struct stat st;
    FILE *fp;
    Buf b;
    int c, i, n;

    if (in[0] == '~' && (in[1] == '/' || !in[1]) && (h = getenv("HOME")) != NULL) {
        snprintf(full, sizeof full, "%s%s", h, in + 1);
        f = full;
    }
    if (stat(f, &st) == 0 && S_ISDIR(st.st_mode)) {
        if (!realpath(f, real)) { setmsg("cannot open directory"); return 0; }
        n = (int)strlen(real);
        if (n > 1) { real[n++] = '/'; real[n] = 0; }
        if (n >= (int)sizeof fname) { setmsg("path too long"); return 0; }
        for (i = 0; i < nbufs; i++) {
            bf = (i == curbuf) ? fname : bufs[i]->fname;
            if (!strcmp(bf, real)) break;
        }
        if (i < nbufs) {
            ed_buf_switch(bufs[i]->name);
        } else {
            strcpy(tmp, real);
            if (n > 1) tmp[n - 1] = 0;
            base = strrchr(tmp, '/');
            base = base ? base + 1 : tmp;
            snprintf(name, sizeof name, "%.60s/", base);
            if (n == 1) strcpy(name, "/");
            for (i = 2; buf_find(name) >= 0; i++) snprintf(name, sizeof name, "%.50s/<%d>", base, i);
            if (!ed_buf_switch(name)) return 0;
            ed_setfile(real);
        }
        dir_fill(real);
        return 1;
    }
    for (i = 0; i < nbufs; i++) {
        bf = (i == curbuf) ? fname : bufs[i]->fname;
        if (bf[0] && same_file(bf, f)) { ed_buf_switch(bufs[i]->name); return 1; }
    }
    base = strrchr(f, '/');
    base = base ? base + 1 : f;
    snprintf(name, sizeof name, "%.60s", base);
    for (i = 2; buf_find(name) >= 0; i++) snprintf(name, sizeof name, "%.50s<%d>", base, i);
    if (!ed_buf_switch(name)) return 0;
    ed_setfile(f);
    fp = fopen(f, "rb");
    if (!fp) { setmsg("(new file)"); return 0; }
    b.b = NULL; b.n = 0; b.cap = 0;
    while ((c = fgetc(fp)) != EOF)
        if (c != '\r') bc(&b, c);
    fclose(fp);
    if (b.n && b.b[b.n - 1] == '\n') b.n--;
    bc(&b, 0);
    ed_insert(b.b);
    free(b.b);
    ed_goto(0, 0);
    dirty = 0;
    return 1;
}

static void cand_add(const char *c)
{
    size_t n = strlen(ctext);
    int i;
    if (ncand >= MAXCAND || strncmp(c, ctext, n)) return;
    for (i = 0; i < ncand; i++)
        if (!strcmp(cand[i], c)) return;
    strncpy(cand[ncand], c, sizeof cand[0] - 1);
    cand[ncand][sizeof cand[0] - 1] = 0;
    ncand++;
}

/* completion generators: they call add() for every possible full string;
 * the core keeps those that start with the typed text. */
void ed_gen_buffers(const char *text, void (*add)(const char *))
{
    int i;
    (void)text;
    for (i = 0; i < nbufs; i++) add(bufs[i]->name);
}

void ed_gen_commands(const char *text, void (*add)(const char *))
{
    int i;
    (void)text;
    for (i = 0; i < ncmds; i++) add(cmds[i].name);
}

void ed_gen_files(const char *text, void (*add)(const char *))
{
    char dir[512], real[1024], path[2048], out[1100];
    const char *sl = strrchr(text, '/'), *base, *h;
    size_t dl = sl ? (size_t)(sl - text) + 1 : 0, bl;
    DIR *d;
    struct dirent *e;
    struct stat st;

    if (!strcmp(text, "~")) { add("~/"); return; }
    if (dl >= sizeof dir) return;
    base = text + dl;
    bl = strlen(base);
    memcpy(dir, text, dl);
    dir[dl] = 0;
    if (dl >= 2 && dir[0] == '~' && dir[1] == '/') {
        h = getenv("HOME");
        if (!h) return;
        snprintf(real, sizeof real, "%s/%s", h, dir + 2);
    } else {
        snprintf(real, sizeof real, "%s", dl ? dir : ".");
    }
    d = opendir(real);
    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (e->d_name[0] == '.' && base[0] != '.') continue;
        if (strncmp(e->d_name, base, bl)) continue;
        snprintf(path, sizeof path, "%s/%s", real, e->d_name);
        snprintf(out, sizeof out, "%s%s%s", dir, e->d_name,
                 (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) ? "/" : "");
        add(out);
    }
    closedir(d);
}

/* TAB: extend buf to the longest common prefix, list matches in the modeline */
static void complete(char *buf, int size,
                     void (*gen)(const char *, void (*)(const char *)))
{
    char text[512];
    const char *sl;
    int i, j, l, off, len;

    strncpy(text, buf, sizeof text - 1);
    text[sizeof text - 1] = 0;
    ctext = text;
    ncand = 0;
    hint[0] = 0;
    gen(text, cand_add);
    if (!ncand) { snprintf(hint, sizeof hint, "[no match]"); return; }
    l = (int)strlen(cand[0]);
    for (i = 1; i < ncand; i++) {
        for (j = 0; j < l && cand[i][j] == cand[0][j]; j++)
            ;
        l = j;
    }
    if (l >= size) l = size - 1;
    if (l > (int)strlen(buf)) { memcpy(buf, cand[0], (size_t)l); buf[l] = 0; }
    if (ncand == 1) { snprintf(hint, sizeof hint, "[sole completion]"); return; }
    sl = strrchr(text, '/');
    off = sl ? (int)(sl - text) + 1 : 0;
    len = snprintf(hint, sizeof hint, "%d matches:", ncand);
    for (i = 0; i < ncand; i++) {
        int k = (int)strlen(cand[i] + off) + 2;
        if (len + k + 4 >= (int)sizeof hint) {
            snprintf(hint + len, sizeof hint - (size_t)len, " ...");
            break;
        }
        len += snprintf(hint + len, sizeof hint - (size_t)len, " %s", cand[i] + off);
    }
}

int ed_prompt_c(const char *p, char *buf, int size,
                void (*gen)(const char *, void (*)(const char *)))
{
    int n = 0, c;
    buf[0] = 0;
    hint[0] = 0;
    prompting = 1;
    for (;;) {
        snprintf(msg, sizeof msg, "%s%s", p, buf);
        refresh();
        c = read_key();
        if (c == C('i')) {
            if (gen) { complete(buf, size, gen); n = (int)strlen(buf); }
            continue;
        }
        hint[0] = 0;
        if (c == C('m') || c == C('j')) {
            prompting = 0;
            msg[0] = 0;
            return 1;
        } else if (c == C('g') || c == 27) {
            prompting = 0;
            setmsg("quit");
            return 0;
        } else if (c == 127 || c == C('h')) {
            if (n > 0) buf[--n] = 0;
        } else if (c == C('u')) {
            n = 0;
            buf[0] = 0;
        } else if (c == C('w')) {
            while (n > 0 && buf[n - 1] == ' ') n--;
            while (n > 0 && buf[n - 1] != ' ' && buf[n - 1] != '/') n--;
            buf[n] = 0;
        } else if (((c >= 32 && c < 127) || (c >= 128 && c < 256)) && n < size - 1) {
            buf[n++] = (char)c;
            buf[n] = 0;
        }
    }
}

int ed_prompt(const char *p, char *buf, int size)
{
    return ed_prompt_c(p, buf, size, NULL);
}

/* compile src to memory and call entry(). states are never freed:
 * bound functions must stay alive. returns 1 on success. */
static int run_src(const char *src, const char *entry, const char *file)
{
    TCCState *s;
    char *full;
    void (*f)(void);
    const char *lp;

    snprintf(curfile, sizeof curfile, "%s", file);
    s = tcc_new();
    if (!s) { setmsg("tcc_new failed"); return 0; }
    tcc_set_error_func(s, NULL, errf);
    lp = getenv("EMC_TCC");
#ifdef TCC_LIBDIR
    if (!lp) lp = TCC_LIBDIR;
#endif
    if (lp) tcc_set_lib_path(s, lp);
    tcc_set_output_type(s, TCC_OUTPUT_MEMORY);
    lp = getenv("EMC_DIR");
    tcc_add_include_path(s, lp ? lp : EMC_DIR);
    EXPORT(ed_x); EXPORT(ed_y); EXPORT(ed_lines); EXPORT(ed_rows);
    EXPORT(ed_line); EXPORT(ed_file); EXPORT(ed_setfile); EXPORT(ed_goto);
    EXPORT(ed_insert); EXPORT(ed_delete); EXPORT(ed_clear);
    EXPORT(ed_modified); EXPORT(ed_set_modified); EXPORT(ed_recenter);
    EXPORT(ed_msg); EXPORT(ed_prompt); EXPORT(ed_bind); EXPORT(ed_prefix);
    EXPORT(ed_prevkey); EXPORT(ed_load); EXPORT(ed_eval); EXPORT(ed_argc);
    EXPORT(ed_argv); EXPORT(ed_quit);
    EXPORT(ed_buf_switch); EXPORT(ed_buf_exists); EXPORT(ed_buf_kill);
    EXPORT(ed_buf_count); EXPORT(ed_buf_name); EXPORT(ed_buf_file);
    EXPORT(ed_buf_modified); EXPORT(ed_buf_cur); EXPORT(ed_buf_prev);
    EXPORT(ed_prompt_c); EXPORT(ed_gen_buffers); EXPORT(ed_gen_commands);
    EXPORT(ed_gen_files);
    EXPORT(ed_win_count); EXPORT(ed_split); EXPORT(ed_win_next);
    EXPORT(ed_win_close); EXPORT(ed_win_only); EXPORT(ed_show);
    EXPORT(ed_modcount); EXPORT(ed_line_len); EXPORT(ed_text); EXPORT(ed_range);
    EXPORT(ed_replace); EXPORT(ed_hl_add); EXPORT(ed_hl_clear);
    EXPORT(ed_watch); EXPORT(ed_unwatch); EXPORT(ed_idle);
    EXPORT(ed_bind_buf); EXPORT(ed_buf_append); EXPORT(ed_buf_set);
    EXPORT(ed_find_file);
    EXPORT(ed_mark_set); EXPORT(ed_mark_clear); EXPORT(ed_mark_y); EXPORT(ed_mark_x);
    EXPORT(ed_zoom_get); EXPORT(ed_zoom_set); EXPORT(ed_center_get); EXPORT(ed_center_set);
    EXPORT(ed_defun); EXPORT(ed_call); EXPORT(ed_cmd_count); EXPORT(ed_cmd_name);
    full = (char *)xrealloc(NULL, strlen(hdr) + strlen(src) + 1);
    strcpy(full, hdr);
    strcat(full, src);
    if (tcc_compile_string(s, full) < 0 || TCC_RELOC(s) < 0) {
        free(full);
        tcc_delete(s);
        return 0;
    }
    free(full);
    f = (void (*)(void))tcc_get_symbol(s, entry);
    if (f) f();
    return 1;
}

static int run_file(const char *path)
{
    char *s = read_all(path);
    int r;
    if (!s) return -1;
    r = run_src(s, "init", path);
    free(s);
    return r;
}

/* name without '/' is looked up in EMC_DIR first, then as given */
int ed_load(const char *name)
{
    char p[512];
    int r;
    const char *d = getenv("EMC_DIR");
    if (!strchr(name, '/')) {
        snprintf(p, sizeof p, "%s/%s", d ? d : EMC_DIR, name);
        r = run_file(p);
        if (r >= 0) return r;
    }
    r = run_file(name);
    if (r >= 0) return r;
    snprintf(msg, sizeof msg, "cannot read %s", name);
    return 0;
}

int ed_eval(const char *code)
{
    char *src;
    int r;
    src = (char *)xrealloc(NULL, strlen(code) + 64);
    sprintf(src, "void __ed_eval(void){ %s ; }\n", code);
    msg[0] = 0;
    r = run_src(src, "__ed_eval", "eval");
    free(src);
    if (r && !msg[0]) setmsg("ok");
    return r;
}

/* ---------- main ---------- */

/* runs before the terminal goes raw so errors stay visible */
static void preflight(void)
{
    char p[512], *s;
    const char *d = getenv("EMC_DIR");
    int ok;

    snprintf(p, sizeof p, "%s/emc.h", d ? d : EMC_DIR);
    s = read_all(p);
    if (!s) {
        fprintf(stderr, "emc: cannot read %s (make install, or set EMC_DIR)\n", p);
        exit(1);
    }
    free(s);
    msg[0] = 0;
    ok = run_src("void init(void){}\n", "init", "selftest");
    if (ok) {
        ok = run_src("#include <string.h>\n"
                     "void init(void){ (void)strlen(\"x\"); }\n",
                     "init", "selftest-libc");
    }
    if (!ok) {
        fprintf(stderr, "emc: libtcc self-test failed: %s\n", msg);
        fprintf(stderr, "emc: need tcc runtime (libtcc1.a) and libc headers.\n");
        fprintf(stderr, "emc: set EMC_TCC=<dir with libtcc1.a>; "
                        "alpine: apk add tcc tcc-libs musl-dev\n");
        exit(1);
    }
    snprintf(p, sizeof p, "%s/entrypoint.c", d ? d : EMC_DIR);
    s = read_all(p);
    if (!s) {
        fprintf(stderr, "emc: cannot read %s (make install, or set EMC_DIR)\n", p);
        exit(1);
    }
    free(s);
    msg[0] = 0;
}

int main(int argc, char **argv)
{
    char p[512], *s, *h;
    int k, i, sel;

    signal(SIGPIPE, SIG_IGN);
    targc = argc;
    targv = argv;
    buf_new("*scratch*");
    buf_load(0);
    preflight();
    raw_on();
    ed_load("entrypoint.c");
    h = getenv("HOME");
    if (h) {
        snprintf(p, sizeof p, "%s/.emc.c", h);
        s = read_all(p);
        if (s) { run_src(s, "init", p); free(s); }
    }
    for (;;) {
        refresh();
        k = read_key();
        msg[0] = 0;
        for (i = 0; i < nprefixes; i++) {
            if (prefixes[i].key == k) {
                setmsg("prefix-");
                refresh();
                k = prefixes[i].base + read_key();
                msg[0] = 0;
                break;
            }
        }
        if (k == 28) exit(0); /* C-\ : emergency exit, always works */
        sel = 0;
        if (k >= SELKEY && k < SELKEY + 256) {      /* shift+arrow: extend selection */
            k -= SELKEY;
            sel = 1;
            if (ed_mark_y() < 0) { ed_mark_set(); shiftmark = 1; }
        }
        prevkey = curkey;
        curkey = k;
        for (i = 0; i < nbb; i++)
            if (bbinds[i].key == k && !strcmp(bbinds[i].buf, bufs[curbuf]->name)) break;
        if (i < nbb) { bbinds[i].fn(); if (shiftmark && !sel) ed_mark_clear(); continue; }
        for (i = 0; i < nbinds; i++)
            if (binds[i].key == k) break;
        if (i < nbinds) binds[i].fn();
        else if ((k >= 32 && k < 127) || (k >= 128 && k < 256)) insert_char(k);
        if (shiftmark && !sel) ed_mark_clear();     /* plain key ends a shift selection */
    }
    return 0;
}
