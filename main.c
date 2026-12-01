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

#define MAXBUF 64
#define MAXCMD 512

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
}

static void del_char(void)
{
    Row *r = &rows[cy];
    Row *q;
    if (cx < r->n) {
        memmove(r->s + cx, r->s + cx + 1, (size_t)(r->n - cx));
        r->n--;
        dirty = 1;
    } else if (cy < nrows - 1) {
        q = &rows[cy + 1];
        r->s = (char *)xrealloc(r->s, (size_t)(r->n + q->n + 1));
        memcpy(r->s + r->n, q->s, (size_t)q->n + 1);
        r->n += q->n;
        row_free(cy + 1);
        dirty = 1;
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

static int rd(void)
{
    int c;
    while ((c = rdt()) < 0)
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

static void refresh(void)
{
    struct winsize w;
    int y, i, j, col, th, rx, n, crow, ccol;
    unsigned char ch;
    char tmp[600];
    Row *r;
    Buf *a = &scr;

    if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_row > 3 && w.ws_col > 0) {
        sr = w.ws_row; sc = w.ws_col;
    } else {
        sr = 24; sc = 80;
    }
    th = sr - 2;
    rx = rx_of(&rows[cy], cx);
    if (cy < roff) roff = cy;
    if (cy >= roff + th) roff = cy - th + 1;
    if (roff < 0) roff = 0;
    if (rx < coff) coff = rx;
    if (rx >= coff + sc) coff = rx - sc + 1;

    a->n = 0;
    bs(a, "\x1b[?25l\x1b[H");
    for (y = 0; y < th; y++) {
        i = roff + y;
        if (i < nrows) {
            r = &rows[i];
            col = 0;
            for (j = 0; j < r->n; j++) {
                ch = (unsigned char)r->s[j];
                if (ch == '\t') {
                    do {
                        if (col >= coff && col < coff + sc) bc(a, ' ');
                        col++;
                    } while (col % 8);
                } else {
                    if (col >= coff && col < coff + sc)
                        bc(a, (ch < 32 || ch == 127) ? '?' : ch);
                    col++;
                }
            }
        } else {
            bs(a, "~");
        }
        bs(a, "\x1b[K\r\n");
    }
    n = snprintf(tmp, sizeof tmp, " -- %s%s  (%d,%d)  %d lines",
                 bufs[curbuf]->name, dirty ? " *" : "",
                 cy + 1, cx + 1, nrows);
    if (n > (int)sizeof tmp - 1) n = (int)sizeof tmp - 1;
    if (n > sc) n = sc;
    bs(a, "\x1b[7m");
    bput(a, tmp, n);
    for (; n < sc; n++) bc(a, ' ');
    bs(a, "\x1b[m\r\n");
    n = (int)strlen(msg);
    if (n > sc) n = sc;
    bput(a, msg, n);
    bs(a, "\x1b[K");
    if (prompting) {
        crow = sr;
        ccol = n + 1;
    } else {
        crow = cy - roff + 1;
        ccol = rx - coff + 1;
    }
    sprintf(tmp, "\x1b[%d;%dH\x1b[?25h", crow, ccol);
    bs(a, tmp);
    write(1, a->b, (size_t)a->n);
}

/* ---------- JIT ---------- */

static const char *hdr =
    "#define C(k) ((k)&31)\n"
    "#define M(k) (256+(k))\n"
    "#define CX(k) (1000+(k))\n"
    "int ed_x(void);int ed_y(void);int ed_lines(void);int ed_rows(void);\n"
    "const char *ed_line(int y);\n"
    "const char *ed_file(void);void ed_setfile(const char *f);\n"
    "void ed_goto(int y,int x);void ed_insert(const char *s);\n"
    "void ed_delete(int n);void ed_clear(void);\n"
    "int ed_modified(void);void ed_set_modified(int m);void ed_recenter(void);\n"
    "void ed_msg(const char *s);\n"
    "int ed_prompt(const char *p,char *buf,int n);\n"
    "void ed_bind(int key,void (*fn)(void));\n"
    "void ed_prefix(int key,int base);int ed_prevkey(void);\n"
    "int ed_load(const char *name);int ed_eval(const char *code);\n"
    "int ed_argc(void);const char *ed_argv(int i);void ed_quit(void);\n"
    "int ed_buf_switch(const char *n);int ed_buf_exists(const char *n);\n"
    "int ed_buf_kill(const char *n);int ed_buf_count(void);\n"
    "const char *ed_buf_name(int i);const char *ed_buf_file(int i);\n"
    "int ed_buf_modified(int i);\n"
    "const char *ed_buf_cur(void);const char *ed_buf_prev(void);\n"
    "void ed_defun(const char *name,void (*fn)(void));int ed_call(const char *name);\n"
    "int ed_cmd_count(void);const char *ed_cmd_name(int i);\n"
    "#line 1\n";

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
int ed_rows(void) { return sr - 2; }
const char *ed_line(int y) { return (y >= 0 && y < nrows) ? rows[y].s : ""; }
const char *ed_file(void) { return fname; }
void ed_setfile(const char *f) { strncpy(fname, f, sizeof fname - 1); fname[sizeof fname - 1] = 0; }
void ed_msg(const char *s) { setmsg(s); }
int ed_modified(void) { return dirty; }
void ed_set_modified(int m) { dirty = m; }
void ed_recenter(void) { roff = cy - (sr - 2) / 2; if (roff < 0) roff = 0; }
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
    if (prevbuf == i) prevbuf = -1;
    else if (prevbuf > i) prevbuf--;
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

int ed_prompt(const char *p, char *buf, int size)
{
    int n = 0, c;
    buf[0] = 0;
    prompting = 1;
    for (;;) {
        snprintf(msg, sizeof msg, "%s%s", p, buf);
        refresh();
        c = read_key();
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
        } else if (((c >= 32 && c < 127) || (c >= 128 && c < 256)) && n < size - 1) {
            buf[n++] = (char)c;
            buf[n] = 0;
        }
    }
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
    int k, i;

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
        prevkey = curkey;
        curkey = k;
        for (i = 0; i < nbinds; i++)
            if (binds[i].key == k) break;
        if (i < nbinds) binds[i].fn();
        else if ((k >= 32 && k < 127) || (k >= 128 && k < 256)) insert_char(k);
    }
    return 0;
}
