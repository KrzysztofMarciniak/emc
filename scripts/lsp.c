/* lsp.c - LSP client for clangd (C/C++) and gopls (Go).
 *
 *   M-.      go to definition        M-,      jump back
 *   M-?      find references         M-/      complete at point
 *   TAB      complete after a name / . / -> / ::, otherwise insert-tab
 *   C-c h    hover (message line)    C-c H    hover (*lsp* window)
 *   C-c r    rename symbol           C-c f    format buffer
 *   C-c d    list diagnostics        C-c n/p  next / previous diagnostic
 *   M-RET    visit line in *references* / *diagnostics*
 *   M-x lsp-start | lsp-stop | lsp-restart | lsp-status | lsp-autoformat |
 * lsp-hints
 *
 * parameter names are shown in front of call arguments as virtual text,
 * strcpy(dst: p, src: s), taken from clangd inlay hints (lsp-hints toggles,
 * EMC_HINTS=0 starts with them off). only the hints near the cursor are asked
 * for.
 *
 * clangd starts by itself when a C/C++ file is current (EMC_LSP=0 disables).
 * gopls starts for .go files; EMC_GOPLS overrides its command.
 * EMC_CLANGD overrides the command, e.g. "clangd --background-index".
 * formatting follows the .clang-format of the project; emc never creates one.
 * EMC_AUTOFORMAT=1 formats a C buffer after 2 seconds without typing (off
 * by default). diagnostics are underlined: red = error, yellow = warning,
 * cyan = note.
 *
 * a reply from clangd is only applied if the buffer it was asked about is
 * unchanged, so slow answers never land in the wrong place. */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "emc.h"

#define TAG 7
#define HTAG 8

enum {
        K_INIT = 1,
        K_DEF,
        K_HOVER,
        K_HOVERBUF,
        K_REFS,
        K_COMP,
        K_RENAME,
        K_FORMAT,
        K_AUTOFORMAT,
        K_HINTS
};

enum {
        NPEND  = 32,
        NDOCS  = 64,
        NJUMP  = 32,
        NITEMS = 256,
        NDIAG  = 256,
        NREFS  = 300
};

/* ---------- json: the core's ed_json_* (arena tree, freed with the root)
 * ---------- */

typedef EdJson J;

static J* jget(J* o, const char* k) { return ed_json_get(o, k); }

static J* jat(J* a, int i) {
        return ed_json_type(a) == ED_JARR ? ed_json_at(a, i) : NULL;
}

static int jlen(J* a) {
        int t = ed_json_type(a);
        return (t == ED_JARR || t == ED_JOBJ) ? ed_json_len(a) : 0;
}

static const char* jstrv(J* j) { return ed_json_str(j, ""); }

static int jint(J* j, int d) { return (int)ed_json_int(j, d); }

/* ---------- paths and uris ---------- */

static int pmax; /* ed_get_max_path_length(), set by init() */

static char* xdup(const char* s) { return strdup(s ? s : ""); }

/* absolute path of f, symlinks resolved when f exists */
static void path_abs(const char* f, char* out, int size) {
        ed_path_abs(f, out, size);
}

/* file:// uri of path, malloc'd */
static char* uri_of(const char* path) {
        char* u = malloc(strlen(path) * 3 + 8);
        ed_uri_from_path(path, u, (int)(strlen(path) * 3 + 8));
        return u;
}

static void uri_path(const char* u, char* out, int size) {
        ed_path_from_uri(u, out, size);
}

static int is_clike(const char* p) {
        const char* e          = strrchr(p, '.');
        static const char* x[] = {".c",  ".h",   ".cc", ".cpp", ".cxx", ".hpp",
                                  ".hh", ".hxx", ".m",  ".mm",  NULL};
        int i;
        if (!e) return 0;
        for (i = 0; x[i]; i++)
                if (!strcmp(e, x[i])) return 1;
        return 0;
}

static int is_go(const char* p) {
        const char* e = strrchr(p, '.');
        return e && !strcmp(e, ".go");
}

static int is_code(const char* p) { return is_clike(p) || is_go(p); }

static const char* lang_of(const char* p) {
        const char* e = strrchr(p, '.');
        if (is_go(p)) return "go";
        return (e && (!strcmp(e, ".c") || !strcmp(e, ".h"))) ? "c" : "cpp";
}

static int cur_path(char* out, int size) {
        const char* f = ed_file();
        if (!f[0]) return 0;
        path_abs(f, out, size);
        return 1;
}

/* ---------- state ---------- */

typedef struct {
        int id, kind, y, x, mod, server;
        char* path;
} Pend;

typedef struct {
        int y0, x0, y1, x1, sev;
        char msg[200];
} Diag;

typedef struct {
        char* path;
        char* text; /* as last sent to the server */
        int version, mod, ndiag;
        Diag* diag;
        int hsent, hmod, hy;
} Doc;

typedef struct {
        char* path;
        int y, x;
} Jump;

/* one server per language. cs selects the one the code below works with */
typedef struct {
        EdProc* proc;
        int gen; /* bumps when the server is dropped: its late callbacks are
                    ignored */
        int up, started, u16, inn, incap;
        char* inb;
} Srv;

static Srv servers[2]; /* 0 = clangd, 1 = gopls */
static int cs;
#define srv (servers[cs].proc)
#define srv_gen (servers[cs].gen)
#define ready (servers[cs].up)
#define tried (servers[cs].started)
#define inb (servers[cs].inb)
#define inn (servers[cs].inn)
#define incap (servers[cs].incap)
#define SRVNAME (cs ? "gopls" : "clangd")

static int nextid = 1;
static int autoformat_on, autoformat_init, hints_on = 1, nhints;
static Pend pend[NPEND];
static Doc docs[NDOCS];
static int ndocs, diag_gen, hl_gen = -1, hl_doc = -2;
static int last_y = -1, last_x = -1, nbufs_seen = -1;
static int last_fmt_mod = -1, mod_seen = -1;
static time_t mod_seen_at;
static char shown[300];
static Jump jstack[NJUMP];
static int njs;

static void server_gone(const char* why);

static void pick(const char* path) { cs = is_go(path); }

static void pick_cur(void) {
        const char* f = ed_file();
        if (is_code(f)) pick(f);
}

/* ---------- columns ----------
 * emc counts bytes. a server that does not accept utf-8 positions (gopls may
 * not) counts UTF-16 units; these convert. */

static int units(const char* l, int bytes) { /* byte column -> server's */
        int i, n = 0;
        if (!servers[cs].u16) return bytes;
        for (i = 0; i < bytes && l[i]; i++) {
                unsigned char c = (unsigned char)l[i];
                if ((c & 0xC0) != 0x80) n += c >= 0xF0 ? 2 : 1;
        }
        return n;
}

static int bytes_of(const char* l, int u) { /* server's column -> byte */
        int i = 0, n = 0;
        if (!servers[cs].u16) return u;
        while (l[i] && n < u) {
                n += (unsigned char)l[i] >= 0xF0 ? 2 : 1;
                for (i++; ((unsigned char)l[i] & 0xC0) == 0x80; i++);
        }
        return i;
}

/* column u of line y in the text the server has for path (else the file) */
static int col_in(const char* path, int y, int u) {
        char line[4096];
        const char* p = NULL;
        int i, n;
        FILE* f;
        if (!servers[cs].u16) return u;
        for (i = 0; i < ndocs; i++)
                if (!strcmp(docs[i].path, path)) p = docs[i].text;
        if (p) {
                while (y > 0 && p) {
                        p = strchr(p, '\n');
                        if (p) p++;
                        y--;
                }
                if (!p) return u;
                n = (int)strcspn(p, "\n");
                if (n >= (int)sizeof line) n = (int)sizeof line - 1;
                memcpy(line, p, (size_t)n);
                line[n] = 0;
        } else {
                if (!(f = fopen(path, "r"))) return u;
                line[0] = 0;
                for (i = 0; i <= y; i++)
                        if (!fgets(line, sizeof line, f)) line[0] = 0;
                fclose(f);
                line[strcspn(line, "\n")] = 0;
        }
        return bytes_of(line, u);
}

/* ---------- sending ---------- */

/* ed_proc_write queues what clangd does not take now and never blocks, so a
 * busy server never freezes emc */
static void send_raw(const char* body) {
        char h[64];
        if (!srv || !body) return;
        snprintf(h, sizeof h, "Content-Length: %d\r\n\r\n", (int)strlen(body));
        if (!ed_proc_write(srv, h, (int)strlen(h)) ||
            !ed_proc_write(srv, body, (int)strlen(body)))
                server_gone("lsp: lost connection to server");
}

/* {"jsonrpc":"2.0", ["id":id,] "method":method, "params":params}; params is
 * JSON text */
static char* envelope(int id, const char* method, const char* params) {
        EdJw* w = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_kstr(w, "jsonrpc", "2.0");
        if (id) ed_jw_kint(w, "id", id);
        ed_jw_kstr(w, "method", method);
        ed_jw_key(w, "params");
        ed_jw_raw(w, params);
        ed_jw_end(w);
        return ed_jw_done(w);
}

static void notify(const char* method, const char* params) {
        char* b = envelope(0, method, params);
        send_raw(b);
        free(b);
}

static int request(const char* method, const char* params, int kind) {
        char p[pmax], *b;
        int i, id = nextid++;
        for (i = 0; i < NPEND && pend[i].id; i++);
        if (i == NPEND) i = 0;
        free(pend[i].path);
        pend[i].id     = id;
        pend[i].server = cs;
        pend[i].kind   = kind;
        pend[i].y      = ed_y();
        pend[i].x      = ed_x();
        pend[i].mod    = ed_modcount();
        pend[i].path   = cur_path(p, sizeof p) ? xdup(p) : NULL;
        b              = envelope(id, method, params);
        send_raw(b);
        free(b);
        return id;
}

/* a reply is only applied while the buffer is still what it was asked about */
static int pend_ok(Pend* p, int need_pos) {
        char cur[pmax];
        if (p->path && (!cur_path(cur, sizeof cur) || strcmp(cur, p->path)))
                return 0;
        if (p->mod != ed_modcount()) return 0;
        if (need_pos && (p->y != ed_y() || p->x != ed_x())) return 0;
        return 1;
}

/* params objects are built open: {"textDocument":{"uri":..}  and the caller may
 * add members (position, range, options ...) before params_end() closes and
 * returns them */
static EdJw* doc_begin(const char* path) {
        char* uri = uri_of(path);
        EdJw* w   = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_key(w, "textDocument");
        ed_jw_obj(w);
        ed_jw_kstr(w, "uri", uri);
        ed_jw_end(w);
        free(uri);
        return w;
}

/* ... plus "position": the cursor */
static EdJw* pos_begin(void) {
        char path[pmax];
        EdJw* w;
        cur_path(path, sizeof path);
        w = doc_begin(path);
        ed_jw_key(w, "position");
        ed_jw_obj(w);
        ed_jw_kint(w, "line", ed_y());
        ed_jw_kint(w, "character", units(ed_line(ed_y()), ed_x()));
        ed_jw_end(w);
        return w;
}

static char* params_end(EdJw* w) {
        ed_jw_end(w);
        return ed_jw_done(w);
}

/* ---------- document sync ---------- */

static int find_doc(const char* path) {
        int i;
        for (i = 0; i < ndocs; i++)
                if (!strcmp(docs[i].path, path)) return i;
        return -1;
}

static int cur_doc(void) {
        char p[pmax];
        if (!cur_path(p, sizeof p)) return -1;
        return find_doc(p);
}

static void sync_doc(void) {
        char path[pmax], *text, *uri, *params;
        int i;
        EdJw* w;

        if (!cur_path(path, sizeof path) || !is_code(path)) return;
        pick(path);
        if (!ready) return;
        i = find_doc(path);
        if (i >= 0 && docs[i].mod == ed_modcount()) return;
        if (i < 0) {
                if (ndocs >= NDOCS) return;
                i = ndocs++;
                memset(&docs[i], 0, sizeof docs[i]);
                docs[i].path    = xdup(path);
                docs[i].version = 1;
        } else {
                docs[i].version++;
        }
        docs[i].mod = ed_modcount();
        text        = ed_text();
        uri         = uri_of(path);
        w           = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_key(w, "textDocument");
        ed_jw_obj(w);
        ed_jw_kstr(w, "uri", uri);
        if (docs[i].version == 1) {
                ed_jw_kstr(w, "languageId", lang_of(path));
                ed_jw_kint(w, "version", 1);
                ed_jw_kstr(w, "text", text);
                ed_jw_end(w);
                params = params_end(w);
                notify("textDocument/didOpen", params);
        } else {
                ed_jw_kint(w, "version", docs[i].version);
                ed_jw_end(w);
                ed_jw_key(w, "contentChanges");
                ed_jw_arr(w);
                ed_jw_obj(w);
                ed_jw_kstr(w, "text", text);
                ed_jw_end(w);
                ed_jw_end(w);
                params = params_end(w);
                notify("textDocument/didChange", params);
        }
        free(params);
        free(uri);
        free(docs[i].text);
        docs[i].text = text;
}

static void close_doc(int i) {
        char* p  = params_end(doc_begin(docs[i].path));
        int keep = cs;
        pick(docs[i].path);
        notify("textDocument/didClose", p);
        cs = keep;
        free(p);
        free(docs[i].path);
        free(docs[i].diag);
        free(docs[i].text);
        memmove(&docs[i], &docs[i + 1], sizeof(Doc) * (size_t)(ndocs - i - 1));
        ndocs--;
        hl_doc = -2;
        diag_gen++;
}

static int doc_open(const char* path) {
        char p[pmax];
        const char* f;
        int i;
        for (i = 0; i < ed_buf_count(); i++) {
                f = ed_buf_file(i);
                if (!f[0]) continue;
                path_abs(f, p, sizeof p);
                if (!strcmp(p, path)) return 1;
        }
        return 0;
}

/* tell clangd about files whose buffer was killed */
static void prune_docs(void) {
        int i;
        for (i = ndocs - 1; i >= 0; i--)
                if (!doc_open(docs[i].path)) close_doc(i);
}

/* ---------- diagnostics ---------- */

static void on_diag(J* params) {
        char path[pmax];
        J *arr = jget(params, "diagnostics"), *d, *r;
        int i, n, k;
        Doc* dc;

        uri_path(jstrv(jget(params, "uri")), path, sizeof path);
        i = find_doc(path);
        if (i < 0) return;
        dc = &docs[i];
        free(dc->diag);
        dc->diag  = NULL;
        dc->ndiag = 0;
        n         = jlen(arr);
        if (n > NDIAG) n = NDIAG;
        if (n) dc->diag = calloc((size_t)n, sizeof(Diag));
        for (k = 0; k < n; k++) {
                Diag* g = &dc->diag[k];
                char* c;
                d      = jat(arr, k);
                r      = jget(d, "range");
                g->y0  = jint(jget(jget(r, "start"), "line"), 0);
                g->x0  = jint(jget(jget(r, "start"), "character"), 0);
                g->y1  = jint(jget(jget(r, "end"), "line"), g->y0);
                g->x1  = jint(jget(jget(r, "end"), "character"), g->x0);
                g->x0  = col_in(path, g->y0, g->x0);
                g->x1  = col_in(path, g->y1, g->x1);
                g->sev = jint(jget(d, "severity"), 1);
                snprintf(g->msg, sizeof g->msg, "%s",
                         jstrv(jget(d, "message")));
                for (c = g->msg; *c; c++)
                        if (*c == '\n') *c = ' ';
        }
        dc->ndiag = n;
        diag_gen++;
}

static const char* sev_name(int s) {
        return s == 1 ? "error" : s == 2 ? "warning" : s == 3 ? "info" : "hint";
}

static void rehighlight(int ci) {
        Doc* dc;
        int k, ln, lx0, lx1, len;
        ed_hl_clear(TAG);
        hl_doc = ci;
        hl_gen = diag_gen;
        if (ci < 0) return;
        dc = &docs[ci];
        for (k = 0; k < dc->ndiag; k++) {
                Diag* g         = &dc->diag[k];
                const char* sgr = g->sev == 1   ? "4;31"
                                  : g->sev == 2 ? "4;33"
                                                : "4;36";
                if (g->sev >= 4) continue; /* hints stay out of the way */
                for (ln = g->y0; ln <= g->y1; ln++) {
                        len = ed_line_len(ln);
                        if (len == 0) continue;
                        lx0 = (ln == g->y0) ? g->x0 : 0;
                        lx1 = (ln == g->y1) ? g->x1 : len;
                        if (lx0 >= len) lx0 = len - 1;
                        if (lx1 <= lx0) lx1 = lx0 + 1;
                        if (lx1 > len) lx1 = len;
                        ed_hl_add(TAG, ln, lx0, lx1, sgr);
                }
        }
}

static int diag_at(Doc* dc, int y, int x) {
        int k;
        for (k = 0; k < dc->ndiag; k++) {
                Diag* g = &dc->diag[k];
                if (g->sev >= 4) continue;
                if ((y > g->y0 || (y == g->y0 && x >= g->x0)) &&
                    (y < g->y1 || (y == g->y1 && x <= g->x1)))
                        return k;
        }
        return -1;
}

/* ---------- jumping ---------- */

static void push_jump(void) {
        char p[pmax];
        if (!cur_path(p, sizeof p)) return;
        if (njs == NJUMP) {
                free(jstack[0].path);
                memmove(&jstack[0], &jstack[1], sizeof(Jump) * (NJUMP - 1));
                njs--;
        }
        jstack[njs].path = xdup(p);
        jstack[njs].y    = ed_y();
        jstack[njs].x    = ed_x();
        njs++;
}

static void goto_loc(const char* path, int y, int x) {
        ed_find_file(path);
        ed_goto(y, x);
        ed_recenter();
}

static void jump_back(void) {
        if (!njs) {
                ed_msg("lsp: jump stack empty");
                return;
        }
        njs--;
        goto_loc(jstack[njs].path, jstack[njs].y, jstack[njs].x);
        free(jstack[njs].path);
        jstack[njs].path = NULL;
}

static int loc_of(J* l, char* path, int psz, int* y, int* x) {
        J *u = jget(l, "uri"), *r = jget(l, "range");
        if (!u) {
                u = jget(l, "targetUri");
                r = jget(l, "targetSelectionRange");
                if (!r) r = jget(l, "targetRange");
        }
        if (!u || !r) return 0;
        uri_path(jstrv(u), path, psz);
        *y = jint(jget(jget(r, "start"), "line"), 0);
        *x = jint(jget(jget(r, "start"), "character"), 0);
        return 1;
}

static void rel_path(const char* p, char* out, int size) {
        ed_path_rel(p, NULL, out, size);
}

static void src_line(const char* path, int want, char* out, int size) {
        FILE* f = fopen(path, "r");
        char line[1024];
        int i = 0;
        char* p;
        out[0] = 0;
        if (!f) return;
        while (fgets(line, sizeof line, f)) {
                if (i++ != want) continue;
                for (p = line; *p == ' ' || *p == '\t'; p++);
                snprintf(out, (size_t)size, "%s", p);
                p = strchr(out, '\n');
                if (p) *p = 0;
                break;
        }
        fclose(f);
}

/* M-RET on "path:line:col: text" */
static void visit(void) {
        const char* l = ed_line(ed_y());
        char path[pmax];
        int i, y = 0, x = 1, k;
        for (i = 0; l[i]; i++) {
                if (l[i] != ':' || !isdigit((unsigned char)l[i + 1])) continue;
                y = atoi(l + i + 1);
                for (k = i + 1; isdigit((unsigned char)l[k]); k++);
                if (l[k] == ':' && isdigit((unsigned char)l[k + 1]))
                        x = atoi(l + k + 1);
                if (i >= pmax) return;
                memcpy(path, l, (size_t)i);
                path[i] = 0;
                if (ed_win_count() > 1) ed_win_next();
                goto_loc(path, y > 0 ? y - 1 : 0, x > 0 ? x - 1 : 0);
                return;
        }
        ed_msg("no location on this line");
}

/* ---------- edits ---------- */

/* apply LSP text edits, last one first so the earlier positions stay valid.
 * with cury/curx (a position in the buffer being edited) the cursor is
 * carried along and put back, so formatting never makes it jump. */
static int apply_edits(const char* path, J* edits, int* cury, int* curx) {
        int n = jlen(edits), i, j, t, *ix, *col = NULL;
        if (!n) return 0;
        if (path) ed_find_file(path);
        for (i = 0; i < n; i++) {
                J* r = jget(jat(edits, i), "range");
                for (j = 0; j < 2; j++) {
                        J* q  = jget(r, j ? "end" : "start");
                        int y = jint(jget(q, "line"), 0);
                        int u = jint(jget(q, "character"), 0);
                        col   = realloc(col, sizeof(int) * (size_t)(2 * n));
                        col[2 * i + j] = bytes_of(ed_line(y), u);
                }
        }
        ix = malloc(sizeof(int) * (size_t)n);
        for (i = 0; i < n; i++) ix[i] = i;
        for (i = 1; i < n; i++) {
                for (j = i; j > 0; j--) {
                        J* a =
                            jget(jget(jat(edits, ix[j - 1]), "range"), "start");
                        J* b = jget(jget(jat(edits, ix[j]), "range"), "start");
                        int ay = jint(jget(a, "line"), 0),
                            by = jint(jget(b, "line"), 0);
                        int ax = jint(jget(a, "character"), 0),
                            bx = jint(jget(b, "character"), 0);
                        if (ay > by || (ay == by && ax >= bx)) break;
                        t         = ix[j];
                        ix[j]     = ix[j - 1];
                        ix[j - 1] = t;
                }
        }
        for (i = 0; i < n; i++) {
                J *e = jat(edits, ix[i]), *r = jget(e, "range");
                int sy         = jint(jget(jget(r, "start"), "line"), 0),
                    sx         = col[2 * ix[i]];
                int ey         = jint(jget(jget(r, "end"), "line"), 0),
                    ex         = col[2 * ix[i] + 1];
                const char* nt = jstrv(jget(e, "newText"));
                if (cury) {
                        int nl = 0, last = 0, k;
                        for (k = 0; nt[k]; k++) {
                                if (nt[k] == '\n') {
                                        nl++;
                                        last = 0;
                                } else
                                        last++;
                        }
                        if (*cury > ey ||
                            (*cury == ey &&
                             *curx >= ex)) { /* cursor after the edit */
                                if (*cury == ey) {
                                        *curx = (nl ? last : sx + last) +
                                                (*curx - ex);
                                        *cury = sy + nl;
                                } else {
                                        *cury += sy + nl - ey;
                                }
                        } else if (*cury > sy || (*cury == sy &&
                                                  *curx > sx)) { /* inside it */
                                *cury = sy;
                                *curx = sx;
                        }
                }
                ed_replace(sy, sx, ey, ex, nt);
        }
        free(ix);
        free(col);
        if (cury) ed_goto(*cury, *curx);
        return n;
}

static void apply_ws_edit(J* we) {
        J *ch = jget(we, "changes"), *dc = jget(we, "documentChanges"), *d;
        char path[pmax], cur[pmax], *orig = strdup(ed_buf_cur());
        int oy = ed_y(), ox = ed_x(), total = 0, files = 0, i, n, here;
        char m[128];

        if (!cur_path(cur, sizeof cur)) cur[0] = 0;
        if (ed_json_type(ch) == ED_JOBJ)
                for (i = 0; i < jlen(ch); i++) {
                        uri_path(ed_json_key(ch, i), path, sizeof path);
                        here = cur[0] && !strcmp(path, cur);
                        n = apply_edits(path, ed_json_at(ch, i),
                                        here ? &oy : NULL, here ? &ox : NULL);
                        if (n) {
                                total += n;
                                files++;
                        }
                }
        for (i = 0; i < jlen(dc); i++) {
                d = jat(dc, i);
                if (!jget(d, "edits")) continue;
                uri_path(jstrv(jget(jget(d, "textDocument"), "uri")), path,
                         sizeof path);
                here = cur[0] && !strcmp(path, cur);
                n    = apply_edits(path, jget(d, "edits"), here ? &oy : NULL,
                                   here ? &ox : NULL);
                if (n) {
                        total += n;
                        files++;
                }
        }
        ed_buf_switch(orig);
        ed_goto(oy, ox);
        free(orig);
        snprintf(m, sizeof m, "lsp: %d edits in %d file(s) (not saved)", total,
                 files);
        ed_msg(m);
}

/* ---------- completion ---------- */

typedef struct {
        char label[96], filt[96];
        char* ins;
        int snip, hasr, y0, x0, y1, x1;
} Item;

static Item items[NITEMS];
static int nitems;

static void items_free(void) {
        int i;
        for (i = 0; i < nitems; i++) free(items[i].ins);
        nitems = 0;
}

static int is_word(int c) { return isalnum((unsigned char)c) || c == '_'; }

/* LSP snippet -> plain text. placeholders are dropped and the cursor goes
 * to the first tab stop; text cut off there gets its open '(' closed.
 * call_follows (a '(' is already after the cursor): keep only the name. */
static char* snippet(const char* s, int call_follows, int* off) {
        EdSb* b = ed_sb_new();
        char* r;
        int depth = 0;
        *off      = -1;
        for (; *s; s++) {
                if (*s == '\\' && s[1]) {
                        s++;
                        ed_sb_put(b, s, 1);
                        continue;
                }
                if (*s == '(' && call_follows) break;
                if (*s == '$' &&
                    (s[1] == '{' || isdigit((unsigned char)s[1]))) {
                        const char* p = s + 1 + (s[1] == '{');
                        int zero = (*p == '0' && !isdigit((unsigned char)p[1]));
                        if (*off < 0) *off = ed_sb_len(b);
                        if (!zero) break;
                        if (s[1] == '{') {
                                while (s[1] && *s != '}') s++;
                        } else {
                                while (isdigit((unsigned char)s[1])) s++;
                        }
                        continue;
                }
                if (*s == '(')
                        depth++;
                else if (*s == ')' && depth > 0)
                        depth--;
                ed_sb_put(b, s, 1);
        }
        while (depth-- > 0) ed_sb_put(b, ")", 1);
        r = strdup(ed_sb_str(b));
        ed_sb_free(b);
        return r;
}

static void apply_item(Item* it) {
        int y = ed_y(), x = ed_x(), y0, x0, y1, x1, k, cy, cx, off = -1, call;
        char* txt;
        if (it->hasr) {
                y0 = it->y0;
                x0 = it->x0;
                y1 = it->y1;
                x1 = it->x1;
        } else {
                const char* ln = ed_line(y);
                for (x0 = x; x0 > 0 && is_word(ln[x0 - 1]); x0--);
                y0 = y1 = y;
                x1      = x;
        }
        call = x1 <= ed_line_len(y1) && ed_line(y1)[x1] == '(';
        txt  = it->snip ? snippet(it->ins, call, &off) : xdup(it->ins);
        ed_replace(y0, x0, y1, x1, txt);
        if (off >= 0) {
                cy = y0;
                cx = x0;
                for (k = 0; k < off; k++) {
                        if (txt[k] == '\n') {
                                cy++;
                                cx = 0;
                        } else
                                cx++;
                }
                ed_goto(cy, cx);
        }
        free(txt);
}

static int has_prefix(const char* s, const char* p, int n, int icase) {
        int i;
        for (i = 0; i < n; i++) {
                if (!s[i]) return 0;
                if (icase ? tolower((unsigned char)s[i]) !=
                                tolower((unsigned char)p[i])
                          : s[i] != p[i])
                        return 0;
        }
        return 1;
}

/* one match: insert it. several: extend to their common prefix and list
 * them in the message line; TAB again once more is typed. */
static void on_completion(J* res, Pend* p) {
        J *arr = (ed_json_type(res) == ED_JOBJ) ? jget(res, "items") : res, *it,
          *te, *r;
        int i, j, n = jlen(arr), y = ed_y(), x = ed_x(), s0, plen, nm = 0, pass,
                  lcp, len;
        int match[NITEMS];
        const char *ln = ed_line(y), *lab, *ft, *txt;
        char list[400], *ext;

        items_free();
        if (!pend_ok(p, 1)) return;
        if (n > NITEMS) n = NITEMS;
        for (i = 0; i < n; i++) {
                Item* m = &items[nitems];
                it      = jat(arr, i);
                lab     = jstrv(jget(it, "label"));
                while (*lab == ' ' || !strncmp(lab, "\xe2\x80\xa2", 3))
                        lab += (*lab == ' ') ? 1 : 3;
                snprintf(m->label, sizeof m->label, "%s", lab);
                ft = jstrv(jget(it, "filterText"));
                snprintf(m->filt, sizeof m->filt, "%s", ft[0] ? ft : m->label);
                te  = jget(it, "textEdit");
                r   = NULL;
                txt = m->label;
                if (te && jget(te, "newText")) {
                        txt = jstrv(jget(te, "newText"));
                        r   = jget(te, "range");
                        if (!r) r = jget(te, "insert");
                } else if (jget(it, "insertText")) {
                        txt = jstrv(jget(it, "insertText"));
                }
                m->snip = jint(jget(it, "insertTextFormat"), 1) == 2;
                m->hasr = r != NULL;
                if (r) {
                        m->y0 = jint(jget(jget(r, "start"), "line"), 0);
                        m->x0 = jint(jget(jget(r, "start"), "character"), 0);
                        m->y1 = jint(jget(jget(r, "end"), "line"), 0);
                        m->x1 = jint(jget(jget(r, "end"), "character"), 0);
                        m->x0 = bytes_of(ed_line(m->y0), m->x0);
                        m->x1 = bytes_of(ed_line(m->y1), m->x1);
                }
                m->ins = xdup(txt);
                nitems++;
        }
        if (!nitems) {
                ed_msg("lsp: no completions");
                return;
        }

        for (s0 = x; s0 > 0 && is_word(ln[s0 - 1]); s0--);
        plen = x - s0;
        for (pass = 0; pass < 2 && !nm; pass++)
                for (i = 0; i < nitems; i++)
                        if (has_prefix(items[i].filt, ln + s0, plen, pass))
                                match[nm++] = i;
        if (!nm) {
                ed_msg("lsp: no completion for this prefix");
                return;
        }
        if (nm == 1) {
                apply_item(&items[match[0]]);
                return;
        }

        lcp = (int)strlen(items[match[0]].filt);
        for (i = 1; i < nm; i++) {
                for (j = 0; j < lcp &&
                            items[match[i]].filt[j] == items[match[0]].filt[j];
                     j++);
                lcp = j;
        }
        if (lcp > plen) {
                ext = malloc((size_t)lcp + 1);
                memcpy(ext, items[match[0]].filt, (size_t)lcp);
                ext[lcp] = 0;
                ed_replace(y, s0, y, x, ext);
                free(ext);
        }
        len = snprintf(list, sizeof list, "lsp: %d matches:", nm);
        for (i = 0; i < nm; i++) {
                int add = (int)strlen(items[match[i]].filt) + 1;
                if (len + add + 16 >= (int)sizeof list) {
                        snprintf(list + len, sizeof list - (size_t)len,
                                 " (+%d more)", nm - i);
                        break;
                }
                len += snprintf(list + len, sizeof list - (size_t)len, " %s",
                                items[match[i]].filt);
        }
        ed_msg(list);
}

/* ---------- hover ---------- */

static void hover_text(J* res, EdSb* out) {
        J *c = jget(res, "contents"), *e;
        int i, t = ed_json_type(c);
        if (!c) return;
        if (t == ED_JSTR)
                ed_sb_s(out, jstrv(c));
        else if (t == ED_JOBJ)
                ed_sb_s(out, jstrv(jget(c, "value")));
        else if (t == ED_JARR)
                for (i = 0; i < jlen(c); i++) {
                        e = jat(c, i);
                        if (i) ed_sb_s(out, "\n");
                        ed_sb_s(out, ed_json_type(e) == ED_JSTR
                                         ? jstrv(e)
                                         : jstrv(jget(e, "value")));
                }
}

/* C-c H: the text in the *lsp* window. C-c h: in a floating window next to the
 * cursor (closes on the next key); one line on the message line if no float
 * fits */
static void on_hover(J* res, int full) {
        EdSb *tb = ed_sb_new(), *o = ed_sb_new(), *lines = ed_sb_new();
        char *t, *l, *nx;
        hover_text(res, tb);
        t = strdup(ed_sb_str(tb)); /* split in place below */
        ed_sb_free(tb);
        if (!t[0]) {
                ed_msg("lsp: no hover info");
                free(t);
                ed_sb_free(o);
                return;
        }
        for (l = t; l; l = nx) {
                nx = strchr(l, '\n');
                if (nx) *nx++ = 0;
                if (!strncmp(l, "```", 3)) continue;
                if (full) {
                        ed_sb_s(o, l);
                        ed_sb_s(o, "\n");
                } else if (l[0]) {
                        if (ed_sb_len(o)) ed_sb_s(o, " ");
                        ed_sb_s(o, l);
                        ed_sb_s(lines, l);
                        ed_sb_s(lines, "\n");
                }
        }
        if (full) {
                ed_buf_set("*lsp*", ed_sb_str(o));
                ed_show("*lsp*");
        } else {
                ed_buf_set("*hover*", ed_sb_str(lines));
                if (!ed_float_at_cursor("*hover*",
                                        ED_FLOAT_BORDER | ED_FLOAT_WRAP))
                        ed_msg(ed_sb_str(o));
        }
        free(t);
        ed_sb_free(o);
        ed_sb_free(lines);
}

/* ---------- formatting / autoformat ---------- */

static void send_format(int kind) {
        char path[pmax], *p;
        EdJw* w;
        cur_path(path, sizeof path);
        w = doc_begin(path);
        ed_jw_key(w, "options");
        ed_jw_obj(w);
        ed_jw_kint(w, "tabSize", 8);
        ed_jw_key(w, "insertSpaces");
        ed_jw_bool(w, 1);
        ed_jw_end(w);
        p = params_end(w);
        request("textDocument/formatting", p, kind);
        free(p);
}

static int autoformat_enabled(void) {
        const char* e;
        if (!autoformat_init) {
                autoformat_init = 1;
                e               = getenv("EMC_AUTOFORMAT");
                autoformat_on   = e && !strcmp(e, "1");
        }
        return autoformat_on;
}

static int cursor_at_space(void) {
        const char* ln = ed_line(ed_y());
        int x          = ed_x();
        if (!ln || x <= 0) return 0;
        return ln[x - 1] == ' ' || ln[x - 1] == '\t';
}

/* only after 2 quiet seconds, never right after a space, once per edit */
static void maybe_autoformat(void) {
        int mod    = ed_modcount();
        time_t now = time(NULL);
        if (!autoformat_enabled()) return;
        if (mod != mod_seen) {
                mod_seen    = mod;
                mod_seen_at = now;
                return;
        }
        if (mod == last_fmt_mod || now - mod_seen_at < 2 || cursor_at_space())
                return;
        last_fmt_mod = mod;
        send_format(K_AUTOFORMAT);
}

/* ---------- responses ---------- */

/* label is a string or a list of parts with "value"; "dst:" shows as "dst: " */
static void hint_text(J* lab, char* out, int size) {
        int i, n = 0, k;
        const char* v;
        if (ed_json_type(lab) == ED_JSTR) {
                snprintf(out, (size_t)size, "%s", jstrv(lab));
        } else {
                out[0] = 0;
                for (i = 0; i < jlen(lab); i++) {
                        v = jstrv(jget(jat(lab, i), "value"));
                        k = (int)strlen(v);
                        if (n + k >= size) break;
                        memcpy(out + n, v, (size_t)k);
                        n += k;
                        out[n] = 0;
                }
        }
        n = (int)strlen(out);
        if (n > 0 && out[n - 1] == ':' && n + 1 < size) {
                out[n]     = ' ';
                out[n + 1] = 0;
        }
}

/* only parameter-name hints (kind 2); type hints (kind 1) are left out */
static void apply_hints(J* res) {
        char t[96];
        J *h, *pos;
        int k, n = jlen(res), y;
        ed_virt_clear(HTAG);
        nhints = 0;
        for (k = 0; k < n; k++) {
                h = jat(res, k);
                if (jint(jget(h, "kind"), 0) != 2) continue;
                pos = jget(h, "position");
                y   = jint(jget(pos, "line"), -1);
                hint_text(jget(h, "label"), t, sizeof t);
                if (y < 0 || !t[0]) continue;
                ed_virt_add(
                    HTAG, y,
                    bytes_of(ed_line(y), jint(jget(pos, "character"), 0)), t,
                    "2;3");
                nhints++;
        }
}

static void on_response(Pend* p, J* res, J* err) {
        char path[pmax], rel[pmax], src[256], m[pmax + 400];
        int y, x, i, n;
        EdSb* b;

        if (err) {
                if (p->kind == K_HINTS) { /* quiet; no support = stop asking */
                        int code = jint(jget(err, "code"), 0);
                        i        = p->path ? find_doc(p->path) : -1;
                        if (code == -32601)
                                hints_on = 0; /* method not found */
                        else if (i >= 0 && (code == -32801 || code == -32800 ||
                                            code == -32802))
                                docs[i].hsent = 0; /* cancelled: ask again */
                        return;
                }
                if (p->kind != K_AUTOFORMAT) {
                        snprintf(m, sizeof m, "lsp: %s",
                                 jstrv(jget(err, "message")));
                        ed_msg(m);
                }
                return;
        }
        switch (p->kind) {
                case K_INIT:
                        ready = 1;
                        servers[cs].u16 =
                            strcmp(jstrv(jget(jget(res, "capabilities"),
                                              "positionEncoding")),
                                   "utf-8") &&
                            strcmp(jstrv(jget(res, "offsetEncoding")), "utf-8");
                        notify("initialized", "{}");
                        snprintf(m, sizeof m, "lsp: %s ready", SRVNAME);
                        ed_msg(m);
                        break;
                case K_DEF:
                        if (ed_json_type(res) == ED_JARR) res = jat(res, 0);
                        if (ed_json_type(res) != ED_JOBJ ||
                            !loc_of(res, path, sizeof path, &y, &x)) {
                                ed_msg("lsp: no definition found");
                                break;
                        }
                        push_jump();
                        goto_loc(path, y, col_in(path, y, x));
                        break;
                case K_HOVER:
                        on_hover(res, 0);
                        break;
                case K_HOVERBUF:
                        on_hover(res, 1);
                        break;
                case K_REFS:
                        n = jlen(res);
                        if (!n) {
                                ed_msg("lsp: no references");
                                break;
                        }
                        b = ed_sb_new();
                        for (i = 0; i < n && i < NREFS; i++) {
                                if (!loc_of(jat(res, i), path, sizeof path, &y,
                                            &x))
                                        continue;
                                x = col_in(path, y, x);
                                rel_path(path, rel, sizeof rel);
                                src_line(path, y, src, sizeof src);
                                snprintf(m, sizeof m, "%s:%d:%d: %s\n", rel,
                                         y + 1, x + 1, src);
                                ed_sb_s(b, m);
                        }
                        ed_buf_set("*references*", ed_sb_str(b));
                        ed_show("*references*");
                        snprintf(
                            m, sizeof m,
                            "lsp: %d references (C-x o, then M-RET to visit)",
                            n);
                        ed_msg(m);
                        ed_sb_free(b);
                        break;
                case K_COMP:
                        on_completion(res, p);
                        break;
                case K_RENAME:
                        if (ed_json_type(res) != ED_JOBJ) {
                                ed_msg("lsp: nothing to rename");
                                break;
                        }
                        apply_ws_edit(res);
                        break;
                case K_FORMAT:
                        if (!pend_ok(p, 0)) {
                                ed_msg("lsp: buffer changed, format canceled");
                                break;
                        }
                        y            = ed_y();
                        x            = ed_x();
                        n            = apply_edits(NULL, res, &y, &x);
                        last_fmt_mod = ed_modcount();
                        if (n) {
                                snprintf(m, sizeof m,
                                         "lsp: formatted (%d edits)", n);
                                ed_msg(m);
                        } else {
                                ed_msg("lsp: already formatted");
                        }
                        break;
                case K_HINTS:
                        if (!pend_ok(
                                p, 0)) { /* buffer moved on: ask again later */
                                i = p->path ? find_doc(p->path) : -1;
                                if (i >= 0) docs[i].hsent = 0;
                                break;
                        }
                        apply_hints(res);
                        break;
                case K_AUTOFORMAT:
                        if (!pend_ok(p, 0) || cursor_at_space()) break;
                        if (jlen(res) > 0) {
                                y = ed_y();
                                x = ed_x();
                                apply_edits(NULL, res, &y, &x);
                                last_fmt_mod = ed_modcount();
                        }
                        break;
        }
}

static void dispatch(char* body) {
        J *m, *id, *method, *r, *e;
        int i, num;
        Pend p;
        char err[80], *reply;
        EdJw* w;

        m = ed_json_parse(body, -1, err, sizeof err);
        if (!m) return;
        id     = jget(m, "id");
        method = jget(m, "method");
        if (method && id) { /* request from the server: answer "nothing" */
                w = ed_jw_new();
                ed_jw_obj(w);
                ed_jw_kstr(w, "jsonrpc", "2.0");
                ed_jw_key(w, "id");
                if (ed_json_type(id) == ED_JSTR)
                        ed_jw_str(w, jstrv(id));
                else
                        ed_jw_int(w, ed_json_int(id, 0));
                ed_jw_key(w, "result");
                if (!strcmp(jstrv(method), "workspace/configuration")) {
                        ed_jw_arr(w);
                        num = jlen(jget(jget(m, "params"), "items"));
                        for (i = 0; i < num; i++) {
                                if (cs)
                                        ed_jw_raw(w,
                                                  "{\"hints\":{"
                                                  "\"parameterNames\":true}}");
                                else
                                        ed_jw_null(w);
                        }
                        ed_jw_end(w);
                } else {
                        ed_jw_null(w);
                }
                ed_jw_end(w);
                reply = ed_jw_done(w);
                send_raw(reply);
                free(reply);
        } else if (method) {
                if (ed_json_type(method) == ED_JSTR &&
                    !strcmp(jstrv(method), "textDocument/publishDiagnostics"))
                        on_diag(jget(m, "params"));
        } else if (id) {
                num = (int)ed_json_int(id, 0);
                for (i = 0; i < NPEND; i++)
                        if (pend[i].id == num) break;
                if (i < NPEND) {
                        p            = pend[i];
                        pend[i].id   = 0;
                        pend[i].path = NULL;
                        r            = jget(m, "result");
                        e            = jget(m, "error");
                        on_response(&p, r, e);
                        free(p.path);
                }
        }
        ed_json_free(m);
}

static void parse_frames(void) {
        char *h, *c, *msgb;
        int cl, hl;

        while (inb && inn > 0) {
                h = strstr(inb, "\r\n\r\n");
                if (!h) return;
                c = strstr(inb, "Content-Length:");
                if (!c || c > h) {
                        hl = (int)(h + 4 - inb);
                        memmove(inb, inb + hl, (size_t)(inn - hl));
                        inn -= hl;
                        inb[inn] = 0;
                        continue;
                }
                cl = atoi(c + 15);
                hl = (int)(h + 4 - inb);
                if (inn - hl < cl) return;
                msgb = malloc((size_t)cl + 1);
                memcpy(msgb, inb + hl, (size_t)cl);
                msgb[cl] = 0;
                memmove(inb, inb + hl + cl, (size_t)(inn - hl - cl));
                inn -= hl + cl;
                inb[inn] = 0;
                dispatch(msgb);
                free(msgb);
                if (!inb) return; /* a handler stopped the server */
        }
}

/* clangd's output, as the core reads it from the pipe */
static void srv_data(EdProc* p, const char* b, int n) {
        int tag = (int)(long)ed_proc_user(p);
        cs      = tag & 1;
        if (tag >> 1 != srv_gen) return; /* a server we already dropped */
        if (inn + n + 1 > incap) {
                incap = (inn + n + 1) * 2;
                inb   = realloc(inb, (size_t)incap);
        }
        memcpy(inb + inn, b, (size_t)n);
        inn += n;
        inb[inn] = 0;
        parse_frames();
}

/* ---------- process ---------- */

static void reset_docs(void) { /* those of the current server */
        int i, k = 0;
        for (i = 0; i < ndocs; i++) {
                if (is_go(docs[i].path) != cs) {
                        docs[k++] = docs[i];
                        continue;
                }
                free(docs[i].path);
                free(docs[i].diag);
                free(docs[i].text);
        }
        ndocs = k;
        for (i = 0; i < NPEND; i++)
                if (pend[i].server == cs) {
                        free(pend[i].path);
                        memset(&pend[i], 0, sizeof pend[i]);
                }
        hl_doc = -2;
        diag_gen++;
}

static void server_gone(const char* why) {
        int was_ready = ready;
        if (srv) {
                srv_gen++;
                ed_proc_stop(srv);
                srv = NULL;
        }
        ready = 0;
        free(inb);
        inb = NULL;
        inn = incap = 0;
        reset_docs();
        ed_hl_clear(TAG);
        ed_virt_clear(HTAG);
        if (why)
                ed_msg(why);
        else if (was_ready)
                ed_msg("lsp: server exited");
        else
                ed_msg(cs ? "lsp: gopls failed to start (install it or set "
                            "EMC_GOPLS)"
                          : "lsp: clangd failed to start (install it or set "
                            "EMC_CLANGD)");
}

static void srv_exit(EdProc* p, int status) {
        int tag = (int)(long)ed_proc_user(p);
        (void)status;
        cs = tag & 1;
        if (tag >> 1 != srv_gen) return; /* we stopped it ourselves */
        srv = NULL;
        server_gone(NULL);
}

static int server_start(void) {
        int n = 0;
        char cmd[512], *t, *uri, *params, cwd[pmax];
        const char *argv[24], *e = getenv(cs ? "EMC_GOPLS" : "EMC_CLANGD");
        const char* home = getenv("HOME");
        char gobin[512];
        EdProcOpts o;
        EdJw* w;

        if (srv) return 1;
        snprintf(gobin, sizeof gobin, "%s/go/bin/gopls", home ? home : "");
        snprintf(cmd, sizeof cmd, "%s",
                 (e && e[0]) ? e
                 : !cs
                     ? "clangd --header-insertion=never --fallback-style=Google"
                 : !access(gobin, X_OK) ? gobin
                                        : "gopls");
        for (t = strtok(cmd, " "); t && n < 23; t = strtok(NULL, " "))
                argv[n++] = t;
        argv[n] = NULL;
        if (!n) {
                ed_msg("lsp: server command is empty");
                return 0;
        }
        memset(&o, 0, sizeof o);
        o.stdin_pipe =
            1; /* the protocol goes through stdin / stdout; stderr is dropped */
        o.max_output = -1; /* a server lives for hours: no output cap */
        o.on_data    = srv_data;
        o.on_exit    = srv_exit;
        o.user       = (void*)(long)((++srv_gen << 1) | cs);
        srv          = ed_proc_start(argv, &o);
        if (!srv) {
                ed_msg("lsp: cannot start the language server");
                return 0;
        }
        tried = 1;

        if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "/");
        if (cs && !getenv("EMC_PROJECT") && cur_path(gobin, sizeof gobin)) {
                /* no project: the nearest go.mod above the file is the root */
                char probe[600], *sl;
                while ((sl = strrchr(gobin, '/')) && sl != gobin) {
                        *sl = 0;
                        snprintf(probe, sizeof probe, "%s/go.mod", gobin);
                        if (!access(probe, F_OK)) {
                                snprintf(cwd, sizeof cwd, "%s", gobin);
                                break;
                        }
                }
        }
        uri = uri_of(cwd);
        w   = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_kint(w, "processId", (long)getpid());
        ed_jw_key(w, "clientInfo");
        ed_jw_obj(w);
        ed_jw_kstr(w, "name", "emc");
        ed_jw_end(w);
        ed_jw_kstr(w, "rootUri", uri);
        ed_jw_key(w, "capabilities");
        ed_jw_raw(
            w,
            "{\"offsetEncoding\":[\"utf-8\"],\"general\":{"
            "\"positionEncodings\":[\"utf-8\"]},"
            "\"textDocument\":{\"publishDiagnostics\":{},\"hover\":{"
            "\"contentFormat\":[\"plaintext\"]},"
            "\"completion\":{\"completionItem\":{\"snippetSupport\":true}},"
            "\"definition\":{},\"references\":{},\"rename\":{},\"formatting\":{"
            "},\"inlayHint\":{}}}");
        ed_jw_end(w);
        params = ed_jw_done(w);
        request("initialize", params, K_INIT);
        free(params);
        free(uri);
        return 1;
}

/* ---------- parameter-name hints ---------- */

static void request_hints(int ci) {
        Doc* dc = &docs[ci];
        char* p;
        EdJw* w;
        int y = ed_y(), r = ed_rows(), y0, y1;
        if (!hints_on) return;
        if (dc->hsent && dc->hmod == ed_modcount() &&
            (ed_lines() <= 4001 || abs(y - dc->hy) <= r))
                return;
        y0 = 0; /* every call in the file ... */
        y1 = ed_lines() - 1;
        if (y1 > 4000) { /* ... unless it is huge */
                y0 = y - 2 * r;
                y1 = y + 2 * r;
                if (y0 < 0) y0 = 0;
                if (y1 > ed_lines() - 1) y1 = ed_lines() - 1;
        }
        w = doc_begin(dc->path);
        ed_jw_key(w, "range");
        ed_jw_obj(w);
        ed_jw_key(w, "start");
        ed_jw_obj(w);
        ed_jw_kint(w, "line", y0);
        ed_jw_kint(w, "character", 0);
        ed_jw_end(w);
        ed_jw_key(w, "end");
        ed_jw_obj(w);
        ed_jw_kint(w, "line", y1);
        ed_jw_kint(w, "character", units(ed_line(y1), ed_line_len(y1)));
        ed_jw_end(w);
        ed_jw_end(w);
        p = params_end(w);
        request("textDocument/inlayHint", p, K_HINTS);
        free(p);
        dc->hsent = 1;
        dc->hmod  = ed_modcount();
        dc->hy    = y;
}

/* ---------- idle: start, sync, highlight, show diagnostic ---------- */

static void idle(void) {
        char p[pmax], m[300];
        int ci, y, x, k;
        const char* e;

        pick_cur();
        if (!srv && !tried && cur_path(p, sizeof p) && is_code(p)) {
                e     = getenv("EMC_LSP");
                tried = 1;
                if (!e || strcmp(e, "0")) server_start();
                return;
        }
        if (ed_buf_count() != nbufs_seen) {
                nbufs_seen = ed_buf_count();
                prune_docs();
        }
        sync_doc();
        pick_cur();
        ci = cur_doc();
        if (ci >= 0 && ready) maybe_autoformat();
        if (ci != hl_doc || hl_gen != diag_gen) rehighlight(ci);
        if (ci < 0 || !ready) return;
        request_hints(ci);
        y = ed_y();
        x = ed_x();
        k = diag_at(&docs[ci], y, x);
        if (k < 0) {
                last_y   = y;
                last_x   = x;
                shown[0] = 0;
                return;
        }
        snprintf(m, sizeof m, "%s: %s", sev_name(docs[ci].diag[k].sev),
                 docs[ci].diag[k].msg);
        if (y == last_y && x == last_x && !strcmp(m, shown)) return;
        last_y = y;
        last_x = x;
        snprintf(shown, sizeof shown, "%s", m);
        ed_msg(m);
}

/* ---------- commands ---------- */

static int ensure(void) {
        char p[pmax];
        if (!cur_path(p, sizeof p) || !is_code(p)) {
                ed_msg("lsp: not a C/C++/Go file buffer");
                return 0;
        }
        pick(p);
        if (!srv) {
                if (server_start())
                        ed_msg("lsp: starting server, try again in a moment");
                return 0;
        }
        if (!ready) {
                ed_msg("lsp: server is still starting");
                return 0;
        }
        sync_doc();
        return 1;
}

/* a request about the cursor position. variant 1: references (with the
 * declaration), variant 2: rename (newName = arg) */
static void simple(const char* method, int kind, int variant, const char* arg) {
        char* p;
        EdJw* w;
        if (!ensure()) return;
        w = pos_begin();
        if (variant == 1) {
                ed_jw_key(w, "context");
                ed_jw_obj(w);
                ed_jw_key(w, "includeDeclaration");
                ed_jw_bool(w, 1);
                ed_jw_end(w);
        } else if (variant == 2) {
                ed_jw_kstr(w, "newName", arg);
        }
        p = params_end(w);
        request(method, p, kind);
        free(p);
}

static void lsp_def(void) { simple("textDocument/definition", K_DEF, 0, NULL); }

static void lsp_hover(void) { simple("textDocument/hover", K_HOVER, 0, NULL); }

static void lsp_hover_buf(void) {
        simple("textDocument/hover", K_HOVERBUF, 0, NULL);
}

static void lsp_refs(void) {
        simple("textDocument/references", K_REFS, 1, NULL);
}

static void lsp_complete(void) {
        simple("textDocument/completion", K_COMP, 0, NULL);
}

/* TAB: complete when a name, '.', '->' or '::' is right before the cursor
 * and clangd is up; in every other case TAB does what it always did. */
static void lsp_tab(void) {
        const char* ln = ed_line(ed_y());
        char p[pmax];
        int x = ed_x(), c, want;

        pick_cur();
        if (ready && x > 0 && cur_path(p, sizeof p) && is_code(p)) {
                c    = (unsigned char)ln[x - 1];
                want = is_word(c) || c == '.' ||
                       (c == '>' && x > 1 && ln[x - 2] == '-') ||
                       (c == ':' && x > 1 && ln[x - 2] == ':');
                if (want) {
                        lsp_complete();
                        return;
                }
        }
        if (!ed_call("insert-tab")) ed_insert("\t");
}

static void lsp_rename(void) {
        char nm[256];
        if (!ensure()) return;
        if (!ed_prompt("rename to: ", nm, sizeof nm) || !nm[0]) return;
        simple("textDocument/rename", K_RENAME, 2, nm);
}

static void lsp_format(void) {
        if (!ensure()) return;
        send_format(K_FORMAT);
}

static void lsp_autoformat_cmd(void) {
        autoformat_enabled();
        autoformat_on = !autoformat_on;
        ed_msg(autoformat_on ? "lsp: autoformat enabled"
                             : "lsp: autoformat disabled");
}

static void lsp_diagnostics(void) {
        EdSb* b = ed_sb_new();
        char rel[pmax], m[pmax + 400];
        int i, k, total = 0;
        for (i = 0; i < ndocs; i++) {
                rel_path(docs[i].path, rel, sizeof rel);
                for (k = 0; k < docs[i].ndiag; k++) {
                        Diag* g = &docs[i].diag[k];
                        snprintf(m, sizeof m, "%s:%d:%d: %s: %s\n", rel,
                                 g->y0 + 1, g->x0 + 1, sev_name(g->sev),
                                 g->msg);
                        ed_sb_s(b, m);
                        total++;
                }
        }
        if (!total) {
                ed_msg("lsp: no diagnostics");
                ed_sb_free(b);
                return;
        }
        ed_buf_set("*diagnostics*", ed_sb_str(b));
        ed_show("*diagnostics*");
        snprintf(m, sizeof m,
                 "lsp: %d diagnostics (C-x o, then M-RET to visit)", total);
        ed_msg(m);
        ed_sb_free(b);
}

static void next_diag(int dir) {
        int ci = cur_doc(), k, best = -1, y = ed_y(), x = ed_x();
        Doc* dc;
        long cur, v, bv = 0;
        char m[300];

        if (ci < 0) {
                ed_msg("lsp: no diagnostics here");
                return;
        }
        dc = &docs[ci];
        if (!dc->ndiag) {
                ed_msg("lsp: no diagnostics here");
                return;
        }
        cur = (long)y * 100000 + x;
        for (k = 0; k < dc->ndiag; k++) {
                v = (long)dc->diag[k].y0 * 100000 + dc->diag[k].x0;
                if (dir > 0 ? v > cur : v < cur) {
                        if (best < 0 || (dir > 0 ? v < bv : v > bv)) {
                                best = k;
                                bv   = v;
                        }
                }
        }
        if (best < 0)
                for (k = 0; k < dc->ndiag; k++) {
                        v = (long)dc->diag[k].y0 * 100000 + dc->diag[k].x0;
                        if (best < 0 || (dir > 0 ? v < bv : v > bv)) {
                                best = k;
                                bv   = v;
                        }
                }
        ed_goto(dc->diag[best].y0, dc->diag[best].x0);
        snprintf(m, sizeof m, "%s: %s", sev_name(dc->diag[best].sev),
                 dc->diag[best].msg);
        ed_msg(m);
}

static void lsp_next(void) { next_diag(1); }

static void lsp_prev(void) { next_diag(-1); }

static void lsp_start(void) {
        pick_cur();
        if (srv) {
                ed_msg("lsp: already running");
                return;
        }
        tried = 0;
        if (server_start()) ed_msg("lsp: starting clangd...");
}

static void lsp_stop(void) {
        pick_cur();
        if (!srv) {
                ed_msg("lsp: not running");
                return;
        }
        server_gone("lsp: stopped");
        tried = 1;
}

static void lsp_restart(void) {
        pick_cur();
        if (srv) server_gone("lsp: restarting");
        tried = 0;
        if (server_start()) ed_msg("lsp: restarting clangd...");
}

/* drop every server; they start again on demand (the project root moved) */
static void lsp_reset(void) {
        for (cs = 0; cs < 2; cs++) {
                if (srv) server_gone("lsp: restarting");
                tried = 0;
        }
        cs = 0;
}

static void lsp_hints(void) {
        int i;
        hints_on = !hints_on;
        for (i = 0; i < ndocs; i++) docs[i].hsent = 0;
        if (!hints_on) ed_virt_clear(HTAG);
        ed_msg(hints_on ? "lsp: parameter hints on"
                        : "lsp: parameter hints off");
}

static void lsp_status(void) {
        char m[200];
        int ci = cur_doc();
        pick_cur();
        snprintf(m, sizeof m,
                 "lsp: %s, %d doc(s), %d diag(s), hints=%s/%d, autoformat=%s",
                 ready ? "ready"
                 : srv ? "starting"
                       : "stopped",
                 ndocs, ci >= 0 ? docs[ci].ndiag : 0, hints_on ? "on" : "off",
                 nhints, autoformat_enabled() ? "on" : "off");
        ed_msg(m);
}

void init(void) {
        pmax = ed_get_max_path_length();
        if (getenv("EMC_HINTS") && !strcmp(getenv("EMC_HINTS"), "0"))
                hints_on = 0;
        ed_bind(M('.'), lsp_def);
        ed_bind(M(','), jump_back);
        ed_bind(M('?'), lsp_refs);
        ed_bind(M('/'), lsp_complete);
        ed_bind(C('i'), lsp_tab);
        ed_defun("lsp-tab", lsp_tab);
        ed_bind(CC('h'), lsp_hover);
        ed_bind(CC('H'), lsp_hover_buf);
        ed_bind(CC('r'), lsp_rename);
        ed_bind(CC('f'), lsp_format);
        ed_bind(CC('d'), lsp_diagnostics);
        ed_bind(CC('n'), lsp_next);
        ed_bind(CC('p'), lsp_prev);
        ed_bind(M(13), visit);
        ed_select_mode_set("*references*", 1);
        ed_select_mode_set("*diagnostics*", 1);
        ed_bind_buf("*references*", C('m'), visit);
        ed_bind_buf("*diagnostics*", C('m'), visit);
        ed_defun("lsp-definition", lsp_def);
        ed_defun("lsp-back", jump_back);
        ed_defun("lsp-references", lsp_refs);
        ed_defun("lsp-complete", lsp_complete);
        ed_defun("lsp-hover", lsp_hover);
        ed_defun("lsp-hover-buffer", lsp_hover_buf);
        ed_defun("lsp-rename", lsp_rename);
        ed_defun("lsp-format", lsp_format);
        ed_defun("lsp-autoformat", lsp_autoformat_cmd);
        ed_defun("lsp-diagnostics", lsp_diagnostics);
        ed_defun("lsp-next-diagnostic", lsp_next);
        ed_defun("lsp-prev-diagnostic", lsp_prev);
        ed_defun("lsp-visit", visit);
        ed_defun("lsp-start", lsp_start);
        ed_defun("lsp-stop", lsp_stop);
        ed_defun("lsp-restart", lsp_restart);
        ed_defun("lsp-status", lsp_status);
        ed_defun("lsp-hints", lsp_hints);
        ed_defun("lsp-reset", lsp_reset);
        ed_idle(idle);
}
