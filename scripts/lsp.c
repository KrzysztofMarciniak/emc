/* lsp.c - LSP client for clangd.
 *
 *   M-.      go to definition        M-,      jump back
 *   M-?      find references         M-/      complete at point
 *   TAB      complete after a name / . / -> / ::, otherwise insert-tab
 *   C-c h    hover (message line)    C-c H    hover (*lsp* window)
 *   C-c r    rename symbol           C-c f    format buffer
 *   C-c d    list diagnostics        C-c n/p  next / previous diagnostic
 *   M-RET    visit line in *references* / *diagnostics*
 *   M-x lsp-start | lsp-stop | lsp-restart | lsp-status | lsp-autoformat | lsp-hints
 *
 * parameter names are shown in front of call arguments as virtual text,
 * strcpy(dst: p, src: s), taken from clangd inlay hints (lsp-hints toggles,
 * EMC_HINTS=0 starts with them off). only the hints near the cursor are asked for.
 *
 * clangd starts by itself when a C/C++ file is current (EMC_LSP=0 disables).
 * EMC_CLANGD overrides the command, e.g. "clangd --background-index".
 * formatting follows the .clang-format of the project; emc never creates one.
 * EMC_AUTOFORMAT=1 formats a C buffer after 2 seconds without typing (off
 * by default). diagnostics are underlined: red = error, yellow = warning,
 * cyan = note.
 *
 * a reply from clangd is only applied if the buffer it was asked about is
 * unchanged, so slow answers never land in the wrong place. */
#include "emc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>

#define TAG 7
#define HTAG 8
enum { K_INIT = 1, K_DEF, K_HOVER, K_HOVERBUF, K_REFS, K_COMP, K_RENAME, K_FORMAT, K_AUTOFORMAT, K_HINTS };
enum { NPEND = 32, NDOCS = 64, NJUMP = 32, NITEMS = 256, NDIAG = 256, NREFS = 300 };

/* ---------- string builder ---------- */

typedef struct { char *p; int n, cap; } SB;

static void sb_put(SB *b, const char *s, int n)
{
        if (b->n + n + 1 > b->cap) {
                b->cap = (b->n + n + 1) * 2;
                b->p   = realloc(b->p, (size_t)b->cap);
        }
        memcpy(b->p + b->n, s, (size_t)n);
        b->n += n;
        b->p[b->n] = 0;
}
static void sb_s(SB *b, const char *s) { sb_put(b, s, (int)strlen(s)); }
static void sb_i(SB *b, int v) { char t[32]; snprintf(t, sizeof t, "%d", v); sb_s(b, t); }
static const char *sb_str(SB *b) { if (!b->p) sb_s(b, ""); return b->p; }

static void sb_q(SB *b, const char *s)
{
        char t[8];
        sb_s(b, "\"");
        for (; *s; s++) {
                unsigned char c = (unsigned char)*s;
                if (c == '"') sb_s(b, "\\\"");
                else if (c == '\\') sb_s(b, "\\\\");
                else if (c == '\n') sb_s(b, "\\n");
                else if (c == '\r') sb_s(b, "\\r");
                else if (c == '\t') sb_s(b, "\\t");
                else if (c < 32) { snprintf(t, sizeof t, "\\u%04x", c); sb_s(b, t); }
                else sb_put(b, s, 1);
        }
        sb_s(b, "\"");
}

/* ---------- json parser ---------- */

typedef struct J { char t; double num; char *s; struct J **v; char **k; int n; } J;
static const char *jp;

static void jws(void) { while (*jp == ' ' || *jp == '\n' || *jp == '\r' || *jp == '\t') jp++; }
static J *jnew(char t) { J *j = calloc(1, sizeof *j); j->t = t; return j; }

static void jfree(J *j)
{
        int i;
        if (!j) return;
        free(j->s);
        for (i = 0; i < j->n; i++) {
                jfree(j->v[i]);
                if (j->k) free(j->k[i]);
        }
        free(j->v);
        free(j->k);
        free(j);
}

static void jadd(J *a, char *key, J *v)
{
        a->v = realloc(a->v, sizeof(J *) * (size_t)(a->n + 1));
        if (a->t == 'o') {
                a->k = realloc(a->k, sizeof(char *) * (size_t)(a->n + 1));
                a->k[a->n] = key;
        }
        a->v[a->n++] = v;
}

static int hex4(const char *p)
{
        int i, v = 0, c;
        for (i = 0; i < 4; i++) {
                c = (unsigned char)p[i];
                if (c >= '0' && c <= '9') c -= '0';
                else if (c >= 'a' && c <= 'f') c = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') c = c - 'A' + 10;
                else return -1;
                v = v * 16 + c;
        }
        return v;
}

static void put_utf8(SB *b, unsigned cp)
{
        char t[4];
        int n;
        if (cp < 0x80) { t[0] = (char)cp; n = 1; }
        else if (cp < 0x800) { t[0] = (char)(0xC0 | (cp >> 6)); t[1] = (char)(0x80 | (cp & 63)); n = 2; }
        else if (cp < 0x10000) {
                t[0] = (char)(0xE0 | (cp >> 12)); t[1] = (char)(0x80 | ((cp >> 6) & 63));
                t[2] = (char)(0x80 | (cp & 63)); n = 3;
        } else {
                t[0] = (char)(0xF0 | (cp >> 18)); t[1] = (char)(0x80 | ((cp >> 12) & 63));
                t[2] = (char)(0x80 | ((cp >> 6) & 63)); t[3] = (char)(0x80 | (cp & 63)); n = 4;
        }
        sb_put(b, t, n);
}

static char *jstr(void)
{
        SB b;
        int cp, lo;
        memset(&b, 0, sizeof b);
        jp++;
        while (*jp && *jp != '"') {
                if (*jp == '\\') {
                        jp++;
                        switch (*jp) {
                        case 'n': sb_put(&b, "\n", 1); break;
                        case 't': sb_put(&b, "\t", 1); break;
                        case 'r': sb_put(&b, "\r", 1); break;
                        case 'b': sb_put(&b, "\b", 1); break;
                        case 'f': sb_put(&b, "\f", 1); break;
                        case 'u':
                                cp = hex4(jp + 1);
                                if (cp < 0) { sb_put(&b, "?", 1); break; }
                                jp += 4;
                                if (cp >= 0xD800 && cp < 0xDC00 && jp[1] == '\\' && jp[2] == 'u') {
                                        lo = hex4(jp + 3);
                                        if (lo >= 0xDC00 && lo < 0xE000) {
                                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                                jp += 6;
                                        }
                                }
                                put_utf8(&b, (unsigned)cp);
                                break;
                        case 0: continue;
                        default: sb_put(&b, jp, 1); break;
                        }
                        jp++;
                } else {
                        sb_put(&b, jp, 1);
                        jp++;
                }
        }
        if (*jp == '"') jp++;
        if (!b.p) sb_s(&b, "");
        return b.p;
}

static J *jval(void)
{
        J *j, *v;
        char *k, *e;
        jws();
        switch (*jp) {
        case '{':
                jp++;
                j = jnew('o');
                jws();
                if (*jp == '}') { jp++; return j; }
                for (;;) {
                        jws();
                        if (*jp != '"') break;
                        k = jstr();
                        jws();
                        if (*jp != ':') { free(k); break; }
                        jp++;
                        v = jval();
                        if (!v) { free(k); break; }
                        jadd(j, k, v);
                        jws();
                        if (*jp == ',') { jp++; continue; }
                        if (*jp == '}') { jp++; return j; }
                        break;
                }
                jfree(j);
                return NULL;
        case '[':
                jp++;
                j = jnew('a');
                jws();
                if (*jp == ']') { jp++; return j; }
                for (;;) {
                        v = jval();
                        if (!v) break;
                        jadd(j, NULL, v);
                        jws();
                        if (*jp == ',') { jp++; continue; }
                        if (*jp == ']') { jp++; return j; }
                        break;
                }
                jfree(j);
                return NULL;
        case '"':
                j = jnew('s');
                j->s = jstr();
                return j;
        case 't':
                if (strncmp(jp, "true", 4)) return NULL;
                jp += 4; j = jnew('b'); j->num = 1; return j;
        case 'f':
                if (strncmp(jp, "false", 5)) return NULL;
                jp += 5; return jnew('b');
        case 'n':
                if (strncmp(jp, "null", 4)) return NULL;
                jp += 4; return jnew('n');
        default:
                if (*jp == '-' || isdigit((unsigned char)*jp)) {
                        j = jnew('i');
                        j->num = strtod(jp, &e);
                        if (e == jp) { jfree(j); return NULL; }
                        jp = e;
                        return j;
                }
                return NULL;
        }
}

static J *jget(J *o, const char *k)
{
        int i;
        if (!o || o->t != 'o') return NULL;
        for (i = 0; i < o->n; i++)
                if (!strcmp(o->k[i], k)) return o->v[i];
        return NULL;
}
static J *jat(J *a, int i) { return (a && a->t == 'a' && i >= 0 && i < a->n) ? a->v[i] : NULL; }
static int jlen(J *a) { return (a && (a->t == 'a' || a->t == 'o')) ? a->n : 0; }
static const char *jstrv(J *j) { return (j && j->t == 's') ? j->s : ""; }
static int jint(J *j, int d) { return (j && j->t == 'i') ? (int)j->num : d; }

/* ---------- paths and uris ---------- */

static int pmax;                /* ed_get_max_path_length(), set by init() */

static char *xdup(const char *s) { return strdup(s ? s : ""); }

/* absolute path of f, symlinks resolved when f exists */
static void path_abs(const char *f, char *out, int size)
{
        char tmp[pmax], cwd[pmax];
        if (realpath(f, tmp)) { snprintf(out, (size_t)size, "%s", tmp); return; }
        if (f[0] == '/') { snprintf(out, (size_t)size, "%s", f); return; }
        if (!getcwd(cwd, sizeof cwd)) cwd[0] = 0;
        while (!strncmp(f, "./", 2)) f += 2;
        snprintf(out, (size_t)size, "%s/%s", cwd, f);
}

/* file:// uri of path, malloc'd */
static char *uri_of(const char *path)
{
        SB b;
        char t[8];
        memset(&b, 0, sizeof b);
        sb_s(&b, "file://");
        for (; *path; path++) {
                unsigned char c = (unsigned char)*path;
                if (isalnum(c) || strchr("/._~-", c)) sb_put(&b, path, 1);
                else { snprintf(t, sizeof t, "%%%02X", c); sb_s(&b, t); }
        }
        return b.p;
}

static void uri_path(const char *u, char *out, int size)
{
        int o = 0;
        if (!strncmp(u, "file://", 7)) u += 7;
        for (; *u && o < size - 1; u++) {
                if (*u == '%' && isxdigit((unsigned char)u[1]) && isxdigit((unsigned char)u[2])) {
                        char t[3];
                        t[0] = u[1]; t[1] = u[2]; t[2] = 0;
                        out[o++] = (char)strtol(t, NULL, 16);
                        u += 2;
                } else out[o++] = *u;
        }
        out[o] = 0;
}

static int is_clike(const char *p)
{
        const char *e = strrchr(p, '.');
        static const char *x[] = { ".c", ".h", ".cc", ".cpp", ".cxx", ".hpp", ".hh", ".hxx", ".m", ".mm", NULL };
        int i;
        if (!e) return 0;
        for (i = 0; x[i]; i++)
                if (!strcmp(e, x[i])) return 1;
        return 0;
}

static const char *lang_of(const char *p)
{
        const char *e = strrchr(p, '.');
        return (e && (!strcmp(e, ".c") || !strcmp(e, ".h"))) ? "c" : "cpp";
}

static int cur_path(char *out, int size)
{
        const char *f = ed_file();
        if (!f[0]) return 0;
        path_abs(f, out, size);
        return 1;
}

/* ---------- state ---------- */

typedef struct { int id, kind, y, x, mod; char *path; } Pend;
typedef struct { int y0, x0, y1, x1, sev; char msg[200]; } Diag;
typedef struct { char *path; int version, mod, ndiag; Diag *diag; int hsent, hmod, hy; } Doc;
typedef struct { char *path; int y, x; } Jump;

static int spid, rfd = -1, wfd = -1, ready, tried, nextid = 1, registered;
static int autoformat_on, autoformat_init, hints_on = 1, nhints;
static char *inb, *outb;
static int inn, incap, outn, outcap;
static Pend pend[NPEND];
static Doc docs[NDOCS];
static int ndocs, diag_gen, hl_gen = -1, hl_doc = -2;
static int last_y = -1, last_x = -1, nbufs_seen = -1;
static int last_fmt_mod = -1, mod_seen = -1;
static time_t mod_seen_at;
static char shown[300];
static Jump jstack[NJUMP];
static int njs;

static void server_gone(const char *why);

/* ---------- sending ---------- */

/* the pipe is non-blocking: what clangd does not take now waits in outb
 * and goes out on the next idle tick, so a busy server never freezes emc */
static void flush_out(void)
{
        int w;
        while (outn > 0 && wfd >= 0) {
                w = (int)write(wfd, outb, (size_t)outn);
                if (w > 0) {
                        memmove(outb, outb + w, (size_t)(outn - w));
                        outn -= w;
                        continue;
                }
                if (w < 0 && (errno == EAGAIN || errno == EINTR)) return;
                server_gone("lsp: lost connection to server");
                return;
        }
}

static void out_put(const char *s, int n)
{
        if (outn + n > outcap) {
                outcap = (outn + n) * 2;
                outb = realloc(outb, (size_t)outcap);
        }
        memcpy(outb + outn, s, (size_t)n);
        outn += n;
}

static void send_raw(const char *body)
{
        char h[64];
        if (wfd < 0) return;
        snprintf(h, sizeof h, "Content-Length: %d\r\n\r\n", (int)strlen(body));
        out_put(h, (int)strlen(h));
        out_put(body, (int)strlen(body));
        flush_out();
}

static void notify(const char *method, const char *params)
{
        SB b;
        memset(&b, 0, sizeof b);
        sb_s(&b, "{\"jsonrpc\":\"2.0\",\"method\":");
        sb_q(&b, method);
        sb_s(&b, ",\"params\":");
        sb_s(&b, params);
        sb_s(&b, "}");
        send_raw(b.p);
        free(b.p);
}

static int request(const char *method, const char *params, int kind)
{
        SB b;
        char p[pmax];
        int i, id = nextid++;
        for (i = 0; i < NPEND && pend[i].id; i++)
                ;
        if (i == NPEND) i = 0;
        free(pend[i].path);
        pend[i].id   = id;
        pend[i].kind = kind;
        pend[i].y    = ed_y();
        pend[i].x    = ed_x();
        pend[i].mod  = ed_modcount();
        pend[i].path = cur_path(p, sizeof p) ? xdup(p) : NULL;
        memset(&b, 0, sizeof b);
        sb_s(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
        sb_i(&b, id);
        sb_s(&b, ",\"method\":");
        sb_q(&b, method);
        sb_s(&b, ",\"params\":");
        sb_s(&b, params);
        sb_s(&b, "}");
        send_raw(b.p);
        free(b.p);
        return id;
}

/* a reply is only applied while the buffer is still what it was asked about */
static int pend_ok(Pend *p, int need_pos)
{
        char cur[pmax];
        if (p->path && (!cur_path(cur, sizeof cur) || strcmp(cur, p->path))) return 0;
        if (p->mod != ed_modcount()) return 0;
        if (need_pos && (p->y != ed_y() || p->x != ed_x())) return 0;
        return 1;
}

static char *doc_params(const char *path, const char *extra)
{
        SB b;
        char *uri = uri_of(path);
        memset(&b, 0, sizeof b);
        sb_s(&b, "{\"textDocument\":{\"uri\":");
        sb_q(&b, uri);
        sb_s(&b, "}");
        if (extra) sb_s(&b, extra);
        sb_s(&b, "}");
        free(uri);
        return b.p;
}

static char *pos_params(const char *extra)
{
        SB b, e;
        char path[pmax], *r;
        memset(&b, 0, sizeof b);
        memset(&e, 0, sizeof e);
        cur_path(path, sizeof path);
        sb_s(&e, ",\"position\":{\"line\":");
        sb_i(&e, ed_y());
        sb_s(&e, ",\"character\":");
        sb_i(&e, ed_x());
        sb_s(&e, "}");
        if (extra) sb_s(&e, extra);
        r = doc_params(path, sb_str(&e));
        free(e.p);
        return r;
}

/* ---------- document sync ---------- */

static int find_doc(const char *path)
{
        int i;
        for (i = 0; i < ndocs; i++)
                if (!strcmp(docs[i].path, path)) return i;
        return -1;
}

static int cur_doc(void)
{
        char p[pmax];
        if (!cur_path(p, sizeof p)) return -1;
        return find_doc(p);
}

static void sync_doc(void)
{
        char path[pmax], *text, *uri;
        int i;
        SB b;

        if (!ready || !cur_path(path, sizeof path) || !is_clike(path)) return;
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
        text = ed_text();
        uri  = uri_of(path);
        memset(&b, 0, sizeof b);
        if (docs[i].version == 1) {
                sb_s(&b, "{\"textDocument\":{\"uri\":");
                sb_q(&b, uri);
                sb_s(&b, ",\"languageId\":");
                sb_q(&b, lang_of(path));
                sb_s(&b, ",\"version\":1,\"text\":");
                sb_q(&b, text);
                sb_s(&b, "}}");
                notify("textDocument/didOpen", b.p);
        } else {
                sb_s(&b, "{\"textDocument\":{\"uri\":");
                sb_q(&b, uri);
                sb_s(&b, ",\"version\":");
                sb_i(&b, docs[i].version);
                sb_s(&b, "},\"contentChanges\":[{\"text\":");
                sb_q(&b, text);
                sb_s(&b, "}]}");
                notify("textDocument/didChange", b.p);
        }
        free(b.p);
        free(uri);
        free(text);
}

static void close_doc(int i)
{
        char *p = doc_params(docs[i].path, NULL);
        notify("textDocument/didClose", p);
        free(p);
        free(docs[i].path);
        free(docs[i].diag);
        memmove(&docs[i], &docs[i + 1], sizeof(Doc) * (size_t)(ndocs - i - 1));
        ndocs--;
        hl_doc = -2;
        diag_gen++;
}

static int doc_open(const char *path)
{
        char p[pmax];
        const char *f;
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
static void prune_docs(void)
{
        int i;
        for (i = ndocs - 1; i >= 0; i--)
                if (!doc_open(docs[i].path)) close_doc(i);
}

/* ---------- diagnostics ---------- */

static void on_diag(J *params)
{
        char path[pmax];
        J *arr = jget(params, "diagnostics"), *d, *r;
        int i, n, k;
        Doc *dc;

        uri_path(jstrv(jget(params, "uri")), path, sizeof path);
        i = find_doc(path);
        if (i < 0) return;
        dc = &docs[i];
        free(dc->diag);
        dc->diag  = NULL;
        dc->ndiag = 0;
        n = jlen(arr);
        if (n > NDIAG) n = NDIAG;
        if (n) dc->diag = calloc((size_t)n, sizeof(Diag));
        for (k = 0; k < n; k++) {
                Diag *g = &dc->diag[k];
                char *c;
                d = jat(arr, k);
                r = jget(d, "range");
                g->y0  = jint(jget(jget(r, "start"), "line"), 0);
                g->x0  = jint(jget(jget(r, "start"), "character"), 0);
                g->y1  = jint(jget(jget(r, "end"), "line"), g->y0);
                g->x1  = jint(jget(jget(r, "end"), "character"), g->x0);
                g->sev = jint(jget(d, "severity"), 1);
                snprintf(g->msg, sizeof g->msg, "%s", jstrv(jget(d, "message")));
                for (c = g->msg; *c; c++)
                        if (*c == '\n') *c = ' ';
        }
        dc->ndiag = n;
        diag_gen++;
}

static const char *sev_name(int s) { return s == 1 ? "error" : s == 2 ? "warning" : s == 3 ? "info" : "hint"; }

static void rehighlight(int ci)
{
        Doc *dc;
        int k, ln, lx0, lx1, len;
        ed_hl_clear(TAG);
        hl_doc = ci;
        hl_gen = diag_gen;
        if (ci < 0) return;
        dc = &docs[ci];
        for (k = 0; k < dc->ndiag; k++) {
                Diag *g = &dc->diag[k];
                const char *sgr = g->sev == 1 ? "4;31" : g->sev == 2 ? "4;33" : "4;36";
                if (g->sev >= 4) continue;              /* hints stay out of the way */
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

static int diag_at(Doc *dc, int y, int x)
{
        int k;
        for (k = 0; k < dc->ndiag; k++) {
                Diag *g = &dc->diag[k];
                if (g->sev >= 4) continue;
                if ((y > g->y0 || (y == g->y0 && x >= g->x0)) &&
                    (y < g->y1 || (y == g->y1 && x <= g->x1))) return k;
        }
        return -1;
}

/* ---------- jumping ---------- */

static void push_jump(void)
{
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

static void goto_loc(const char *path, int y, int x)
{
        ed_find_file(path);
        ed_goto(y, x);
        ed_recenter();
}

static void jump_back(void)
{
        if (!njs) { ed_msg("lsp: jump stack empty"); return; }
        njs--;
        goto_loc(jstack[njs].path, jstack[njs].y, jstack[njs].x);
        free(jstack[njs].path);
        jstack[njs].path = NULL;
}

static int loc_of(J *l, char *path, int psz, int *y, int *x)
{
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

static void rel_path(const char *p, char *out, int size)
{
        char cwd[pmax];
        size_t n;
        if (getcwd(cwd, sizeof cwd)) {
                n = strlen(cwd);
                if (!strncmp(p, cwd, n) && p[n] == '/') { snprintf(out, (size_t)size, "%s", p + n + 1); return; }
        }
        snprintf(out, (size_t)size, "%s", p);
}

static void src_line(const char *path, int want, char *out, int size)
{
        FILE *f = fopen(path, "r");
        char line[1024];
        int i = 0;
        char *p;
        out[0] = 0;
        if (!f) return;
        while (fgets(line, sizeof line, f)) {
                if (i++ != want) continue;
                for (p = line; *p == ' ' || *p == '\t'; p++)
                        ;
                snprintf(out, (size_t)size, "%s", p);
                p = strchr(out, '\n');
                if (p) *p = 0;
                break;
        }
        fclose(f);
}

/* M-RET on "path:line:col: text" */
static void visit(void)
{
        const char *l = ed_line(ed_y());
        char path[pmax];
        int i, y = 0, x = 1, k;
        for (i = 0; l[i]; i++) {
                if (l[i] != ':' || !isdigit((unsigned char)l[i + 1])) continue;
                y = atoi(l + i + 1);
                for (k = i + 1; isdigit((unsigned char)l[k]); k++)
                        ;
                if (l[k] == ':' && isdigit((unsigned char)l[k + 1])) x = atoi(l + k + 1);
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
static int apply_edits(const char *path, J *edits, int *cury, int *curx)
{
        int n = jlen(edits), i, j, t, *ix;
        if (!n) return 0;
        if (path) ed_find_file(path);
        ix = malloc(sizeof(int) * (size_t)n);
        for (i = 0; i < n; i++) ix[i] = i;
        for (i = 1; i < n; i++) {
                for (j = i; j > 0; j--) {
                        J *a = jget(jget(jat(edits, ix[j - 1]), "range"), "start");
                        J *b = jget(jget(jat(edits, ix[j]), "range"), "start");
                        int ay = jint(jget(a, "line"), 0), by = jint(jget(b, "line"), 0);
                        int ax = jint(jget(a, "character"), 0), bx = jint(jget(b, "character"), 0);
                        if (ay > by || (ay == by && ax >= bx)) break;
                        t = ix[j]; ix[j] = ix[j - 1]; ix[j - 1] = t;
                }
        }
        for (i = 0; i < n; i++) {
                J *e = jat(edits, ix[i]), *r = jget(e, "range");
                int sy = jint(jget(jget(r, "start"), "line"), 0), sx = jint(jget(jget(r, "start"), "character"), 0);
                int ey = jint(jget(jget(r, "end"), "line"), 0), ex = jint(jget(jget(r, "end"), "character"), 0);
                const char *nt = jstrv(jget(e, "newText"));
                if (cury) {
                        int nl = 0, last = 0, k;
                        for (k = 0; nt[k]; k++) {
                                if (nt[k] == '\n') { nl++; last = 0; }
                                else last++;
                        }
                        if (*cury > ey || (*cury == ey && *curx >= ex)) {        /* cursor after the edit */
                                if (*cury == ey) {
                                        *curx = (nl ? last : sx + last) + (*curx - ex);
                                        *cury = sy + nl;
                                } else {
                                        *cury += sy + nl - ey;
                                }
                        } else if (*cury > sy || (*cury == sy && *curx > sx)) {  /* inside it */
                                *cury = sy;
                                *curx = sx;
                        }
                }
                ed_replace(sy, sx, ey, ex, nt);
        }
        free(ix);
        if (cury) ed_goto(*cury, *curx);
        return n;
}

static void apply_ws_edit(J *we)
{
        J *ch = jget(we, "changes"), *dc = jget(we, "documentChanges"), *d;
        char path[pmax], cur[pmax], *orig = strdup(ed_buf_cur());
        int oy = ed_y(), ox = ed_x(), total = 0, files = 0, i, n, here;
        char m[128];

        if (!cur_path(cur, sizeof cur)) cur[0] = 0;
        if (ch && ch->t == 'o')
                for (i = 0; i < ch->n; i++) {
                        uri_path(ch->k[i], path, sizeof path);
                        here = cur[0] && !strcmp(path, cur);
                        n = apply_edits(path, ch->v[i], here ? &oy : NULL, here ? &ox : NULL);
                        if (n) { total += n; files++; }
                }
        for (i = 0; i < jlen(dc); i++) {
                d = jat(dc, i);
                if (!jget(d, "edits")) continue;
                uri_path(jstrv(jget(jget(d, "textDocument"), "uri")), path, sizeof path);
                here = cur[0] && !strcmp(path, cur);
                n = apply_edits(path, jget(d, "edits"), here ? &oy : NULL, here ? &ox : NULL);
                if (n) { total += n; files++; }
        }
        ed_buf_switch(orig);
        ed_goto(oy, ox);
        free(orig);
        snprintf(m, sizeof m, "lsp: %d edits in %d file(s) (not saved)", total, files);
        ed_msg(m);
}

/* ---------- completion ---------- */

typedef struct { char label[96], filt[96]; char *ins; int snip, hasr, y0, x0, y1, x1; } Item;
static Item items[NITEMS];
static int nitems;

static void items_free(void)
{
        int i;
        for (i = 0; i < nitems; i++) free(items[i].ins);
        nitems = 0;
}

static int is_word(int c) { return isalnum((unsigned char)c) || c == '_'; }

/* LSP snippet -> plain text. placeholders are dropped and the cursor goes
 * to the first tab stop; text cut off there gets its open '(' closed.
 * call_follows (a '(' is already after the cursor): keep only the name. */
static char *snippet(const char *s, int call_follows, int *off)
{
        SB b;
        int depth = 0;
        memset(&b, 0, sizeof b);
        *off = -1;
        for (; *s; s++) {
                if (*s == '\\' && s[1]) { s++; sb_put(&b, s, 1); continue; }
                if (*s == '(' && call_follows) break;
                if (*s == '$' && (s[1] == '{' || isdigit((unsigned char)s[1]))) {
                        const char *p = s + 1 + (s[1] == '{');
                        int zero = (*p == '0' && !isdigit((unsigned char)p[1]));
                        if (*off < 0) *off = b.n;
                        if (!zero) break;
                        if (s[1] == '{') { while (s[1] && *s != '}') s++; }
                        else { while (isdigit((unsigned char)s[1])) s++; }
                        continue;
                }
                if (*s == '(') depth++;
                else if (*s == ')' && depth > 0) depth--;
                sb_put(&b, s, 1);
        }
        while (depth-- > 0) sb_put(&b, ")", 1);
        sb_str(&b);
        return b.p;
}

static void apply_item(Item *it)
{
        int y = ed_y(), x = ed_x(), y0, x0, y1, x1, k, cy, cx, off = -1, call;
        char *txt;
        if (it->hasr) {
                y0 = it->y0; x0 = it->x0; y1 = it->y1; x1 = it->x1;
        } else {
                const char *ln = ed_line(y);
                for (x0 = x; x0 > 0 && is_word(ln[x0 - 1]); x0--)
                        ;
                y0 = y1 = y;
                x1 = x;
        }
        call = x1 <= ed_line_len(y1) && ed_line(y1)[x1] == '(';
        txt  = it->snip ? snippet(it->ins, call, &off) : xdup(it->ins);
        ed_replace(y0, x0, y1, x1, txt);
        if (off >= 0) {
                cy = y0;
                cx = x0;
                for (k = 0; k < off; k++) {
                        if (txt[k] == '\n') { cy++; cx = 0; }
                        else cx++;
                }
                ed_goto(cy, cx);
        }
        free(txt);
}

static int has_prefix(const char *s, const char *p, int n, int icase)
{
        int i;
        for (i = 0; i < n; i++) {
                if (!s[i]) return 0;
                if (icase ? tolower((unsigned char)s[i]) != tolower((unsigned char)p[i]) : s[i] != p[i]) return 0;
        }
        return 1;
}

/* one match: insert it. several: extend to their common prefix and list
 * them in the message line; TAB again once more is typed. */
static void on_completion(J *res, Pend *p)
{
        J *arr = (res && res->t == 'o') ? jget(res, "items") : res, *it, *te, *r;
        int i, j, n = jlen(arr), y = ed_y(), x = ed_x(), s0, plen, nm = 0, pass, lcp, len;
        int match[NITEMS];
        const char *ln = ed_line(y), *lab, *ft, *txt;
        char list[400], *ext;

        items_free();
        if (!pend_ok(p, 1)) return;
        if (n > NITEMS) n = NITEMS;
        for (i = 0; i < n; i++) {
                Item *m = &items[nitems];
                it  = jat(arr, i);
                lab = jstrv(jget(it, "label"));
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
                }
                m->ins = xdup(txt);
                nitems++;
        }
        if (!nitems) { ed_msg("lsp: no completions"); return; }

        for (s0 = x; s0 > 0 && is_word(ln[s0 - 1]); s0--)
                ;
        plen = x - s0;
        for (pass = 0; pass < 2 && !nm; pass++)
                for (i = 0; i < nitems; i++)
                        if (has_prefix(items[i].filt, ln + s0, plen, pass)) match[nm++] = i;
        if (!nm) { ed_msg("lsp: no completion for this prefix"); return; }
        if (nm == 1) { apply_item(&items[match[0]]); return; }

        lcp = (int)strlen(items[match[0]].filt);
        for (i = 1; i < nm; i++) {
                for (j = 0; j < lcp && items[match[i]].filt[j] == items[match[0]].filt[j]; j++)
                        ;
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
                        snprintf(list + len, sizeof list - (size_t)len, " (+%d more)", nm - i);
                        break;
                }
                len += snprintf(list + len, sizeof list - (size_t)len, " %s", items[match[i]].filt);
        }
        ed_msg(list);
}

/* ---------- hover ---------- */

static void hover_text(J *res, SB *out)
{
        J *c = jget(res, "contents"), *e;
        int i;
        if (!c) return;
        if (c->t == 's') sb_s(out, c->s);
        else if (c->t == 'o') sb_s(out, jstrv(jget(c, "value")));
        else if (c->t == 'a')
                for (i = 0; i < c->n; i++) {
                        e = c->v[i];
                        if (i) sb_s(out, "\n");
                        sb_s(out, e->t == 's' ? e->s : jstrv(jget(e, "value")));
                }
}

static void on_hover(J *res, int full)
{
        SB t, o;
        char *l, *nx;
        memset(&t, 0, sizeof t);
        memset(&o, 0, sizeof o);
        hover_text(res, &t);
        if (!t.p || !t.p[0]) { ed_msg("lsp: no hover info"); free(t.p); return; }
        for (l = t.p; l; l = nx) {
                nx = strchr(l, '\n');
                if (nx) *nx++ = 0;
                if (!strncmp(l, "```", 3)) continue;
                if (full) { sb_s(&o, l); sb_s(&o, "\n"); }
                else if (l[0]) { if (o.n) sb_s(&o, " "); sb_s(&o, l); }
        }
        if (full) { ed_buf_set("*lsp*", sb_str(&o)); ed_show("*lsp*"); }
        else ed_msg(sb_str(&o));
        free(t.p);
        free(o.p);
}

/* ---------- formatting / autoformat ---------- */

static void send_format(int kind)
{
        char path[pmax], *p;
        cur_path(path, sizeof path);
        p = doc_params(path, ",\"options\":{\"tabSize\":8,\"insertSpaces\":true}");
        request("textDocument/formatting", p, kind);
        free(p);
}

static int autoformat_enabled(void)
{
        const char *e;
        if (!autoformat_init) {
                autoformat_init = 1;
                e = getenv("EMC_AUTOFORMAT");
                autoformat_on = e && !strcmp(e, "1");
        }
        return autoformat_on;
}

static int cursor_at_space(void)
{
        const char *ln = ed_line(ed_y());
        int x = ed_x();
        if (!ln || x <= 0) return 0;
        return ln[x - 1] == ' ' || ln[x - 1] == '\t';
}

/* only after 2 quiet seconds, never right after a space, once per edit */
static void maybe_autoformat(void)
{
        int mod = ed_modcount();
        time_t now = time(NULL);
        if (!autoformat_enabled()) return;
        if (mod != mod_seen) { mod_seen = mod; mod_seen_at = now; return; }
        if (mod == last_fmt_mod || now - mod_seen_at < 2 || cursor_at_space()) return;
        last_fmt_mod = mod;
        send_format(K_AUTOFORMAT);
}

/* ---------- responses ---------- */

/* label is a string or a list of parts with "value"; "dst:" shows as "dst: " */
static void hint_text(J *lab, char *out, int size)
{
        int i, n = 0, k;
        const char *v;
        if (lab && lab->t == 's') {
                snprintf(out, (size_t)size, "%s", lab->s);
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
        if (n > 0 && out[n - 1] == ':' && n + 1 < size) { out[n] = ' '; out[n + 1] = 0; }
}

/* only parameter-name hints (kind 2); type hints (kind 1) are left out */
static void apply_hints(J *res)
{
        char t[96];
        J *h, *pos;
        int k, n = jlen(res), y;
        ed_virt_clear(HTAG);
        nhints = 0;
        for (k = 0; k < n; k++) {
                h = jat(res, k);
                if (jint(jget(h, "kind"), 0) != 2) continue;
                pos = jget(h, "position");
                y = jint(jget(pos, "line"), -1);
                hint_text(jget(h, "label"), t, sizeof t);
                if (y < 0 || !t[0]) continue;
                ed_virt_add(HTAG, y, jint(jget(pos, "character"), 0), t, "2;3");
                nhints++;
        }
}

static void on_response(Pend *p, J *res, J *err)
{
        char path[pmax], rel[pmax], src[256], m[pmax + 400];
        int y, x, i, n;
        SB b;

        if (err) {
                if (p->kind == K_HINTS) {       /* quiet; no support = stop asking */
                        int code = jint(jget(err, "code"), 0);
                        i = p->path ? find_doc(p->path) : -1;
                        if (code == -32601) hints_on = 0;       /* method not found */
                        else if (i >= 0 && (code == -32801 || code == -32800 || code == -32802))
                                docs[i].hsent = 0;              /* cancelled: ask again */
                        return;
                }
                if (p->kind != K_AUTOFORMAT) {
                        snprintf(m, sizeof m, "lsp: %s", jstrv(jget(err, "message")));
                        ed_msg(m);
                }
                return;
        }
        switch (p->kind) {
        case K_INIT:
                ready = 1;
                notify("initialized", "{}");
                ed_msg("lsp: clangd ready");
                break;
        case K_DEF:
                if (res && res->t == 'a') res = jat(res, 0);
                if (!res || res->t != 'o' || !loc_of(res, path, sizeof path, &y, &x)) {
                        ed_msg("lsp: no definition found");
                        break;
                }
                push_jump();
                goto_loc(path, y, x);
                break;
        case K_HOVER: on_hover(res, 0); break;
        case K_HOVERBUF: on_hover(res, 1); break;
        case K_REFS:
                n = jlen(res);
                if (!n) { ed_msg("lsp: no references"); break; }
                memset(&b, 0, sizeof b);
                for (i = 0; i < n && i < NREFS; i++) {
                        if (!loc_of(jat(res, i), path, sizeof path, &y, &x)) continue;
                        rel_path(path, rel, sizeof rel);
                        src_line(path, y, src, sizeof src);
                        snprintf(m, sizeof m, "%s:%d:%d: %s\n", rel, y + 1, x + 1, src);
                        sb_s(&b, m);
                }
                ed_buf_set("*references*", sb_str(&b));
                ed_show("*references*");
                snprintf(m, sizeof m, "lsp: %d references (C-x o, then M-RET to visit)", n);
                ed_msg(m);
                free(b.p);
                break;
        case K_COMP: on_completion(res, p); break;
        case K_RENAME:
                if (!res || res->t != 'o') { ed_msg("lsp: nothing to rename"); break; }
                apply_ws_edit(res);
                break;
        case K_FORMAT:
                if (!pend_ok(p, 0)) { ed_msg("lsp: buffer changed, format canceled"); break; }
                y = ed_y(); x = ed_x();
                n = apply_edits(NULL, res, &y, &x);
                last_fmt_mod = ed_modcount();
                if (n) {
                        snprintf(m, sizeof m, "lsp: formatted (%d edits)", n);
                        ed_msg(m);
                } else {
                        ed_msg("lsp: already formatted");
                }
                break;
        case K_HINTS:
                if (!pend_ok(p, 0)) {           /* buffer moved on: ask again later */
                        i = p->path ? find_doc(p->path) : -1;
                        if (i >= 0) docs[i].hsent = 0;
                        break;
                }
                apply_hints(res);
                break;
        case K_AUTOFORMAT:
                if (!pend_ok(p, 0) || cursor_at_space()) break;
                if (jlen(res) > 0) {
                        y = ed_y(); x = ed_x();
                        apply_edits(NULL, res, &y, &x);
                        last_fmt_mod = ed_modcount();
                }
                break;
        }
}

static void dispatch(char *body)
{
        J *m, *id, *method, *r, *e;
        int i, num;
        Pend p;
        SB b;

        jp = body;
        m  = jval();
        if (!m) return;
        id     = jget(m, "id");
        method = jget(m, "method");
        if (method && id) {             /* request from the server: answer "nothing" */
                memset(&b, 0, sizeof b);
                sb_s(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
                if (id->t == 's') sb_q(&b, id->s); else sb_i(&b, (int)id->num);
                sb_s(&b, ",\"result\":null}");
                send_raw(b.p);
                free(b.p);
        } else if (method) {
                if (method->t == 's' && !strcmp(method->s, "textDocument/publishDiagnostics"))
                        on_diag(jget(m, "params"));
        } else if (id) {
                num = (int)id->num;
                for (i = 0; i < NPEND; i++)
                        if (pend[i].id == num) break;
                if (i < NPEND) {
                        p = pend[i];
                        pend[i].id   = 0;
                        pend[i].path = NULL;
                        r = jget(m, "result");
                        e = jget(m, "error");
                        on_response(&p, r, e);
                        free(p.path);
                }
        }
        jfree(m);
}

static void parse_frames(void)
{
        char *h, *c, *msgb;
        int cl, hl;

        while (inb && inn > 0) {
                h = strstr(inb, "\r\n\r\n");
                if (!h) return;
                c = strstr(inb, "Content-Length:");
                if (!c || c > h) {
                        hl = (int)(h + 4 - inb);
                        memmove(inb, inb + hl, (size_t)(inn - hl));
                        inn -= hl; inb[inn] = 0;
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
                if (!inb) return;       /* a handler stopped the server */
        }
}

static void srv_read(int fd)
{
        char b[8192];
        int n;
        for (;;) {
                n = (int)read(fd, b, sizeof b);
                if (n > 0) {
                        if (inn + n + 1 > incap) {
                                incap = (inn + n + 1) * 2;
                                inb   = realloc(inb, (size_t)incap);
                        }
                        memcpy(inb + inn, b, (size_t)n);
                        inn += n;
                        inb[inn] = 0;
                        continue;
                }
                if (n == 0) { server_gone(NULL); return; }
                break;
        }
        parse_frames();
        flush_out();
}

/* ---------- process ---------- */

static void reset_docs(void)
{
        int i;
        for (i = 0; i < ndocs; i++) { free(docs[i].path); free(docs[i].diag); }
        ndocs = 0;
        for (i = 0; i < NPEND; i++) free(pend[i].path);
        memset(pend, 0, sizeof pend);
        hl_doc = -2;
        diag_gen++;
}

static void server_gone(const char *why)
{
        int was_ready = ready;
        if (rfd >= 0) { ed_unwatch(rfd); close(rfd); }
        if (wfd >= 0) close(wfd);
        rfd = wfd = -1;
        if (spid > 0) { kill(spid, SIGTERM); waitpid(spid, NULL, 0); }
        spid = 0;
        ready = 0;
        free(inb);
        inb = NULL; inn = incap = 0;
        free(outb);
        outb = NULL; outn = outcap = 0;
        reset_docs();
        ed_hl_clear(TAG);
        ed_virt_clear(HTAG);
        if (why) ed_msg(why);
        else ed_msg(was_ready ? "lsp: server exited" : "lsp: clangd failed to start (install it or set EMC_CLANGD)");
}

static void cleanup(void) { if (spid > 0) kill(spid, SIGTERM); }

static int server_start(void)
{
        int in[2], out[2], n = 0;
        char cmd[512], *argv[24], *t, *uri;
        const char *e = getenv("EMC_CLANGD");
        char cwd[pmax];
        SB p;

        if (spid > 0) return 1;
        snprintf(cmd, sizeof cmd, "%s", (e && e[0]) ? e : "clangd --header-insertion=never --fallback-style=Google");
        for (t = strtok(cmd, " "); t && n < 23; t = strtok(NULL, " ")) argv[n++] = t;
        argv[n] = NULL;
        if (!n) { ed_msg("lsp: EMC_CLANGD is empty"); return 0; }
        if (pipe(in) < 0 || pipe(out) < 0) { ed_msg("lsp: pipe failed"); return 0; }
        spid = fork();
        if (spid < 0) { spid = 0; ed_msg("lsp: fork failed"); return 0; }
        if (spid == 0) {
                int dn = open("/dev/null", O_WRONLY);
                dup2(in[0], 0);
                dup2(out[1], 1);
                if (dn >= 0) dup2(dn, 2);
                close(in[0]); close(in[1]); close(out[0]); close(out[1]);
                execvp(argv[0], argv);
                _exit(127);
        }
        close(in[0]);
        close(out[1]);
        rfd = out[0];
        wfd = in[1];
        fcntl(rfd, F_SETFL, O_NONBLOCK);
        fcntl(wfd, F_SETFL, O_NONBLOCK);
        fcntl(rfd, F_SETFD, FD_CLOEXEC);
        fcntl(wfd, F_SETFD, FD_CLOEXEC);
        if (!registered) { atexit(cleanup); registered = 1; }
        tried = 1;
        ed_watch(rfd, srv_read);

        if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "/");
        uri = uri_of(cwd);
        memset(&p, 0, sizeof p);
        sb_s(&p, "{\"processId\":");
        sb_i(&p, (int)getpid());
        sb_s(&p, ",\"clientInfo\":{\"name\":\"emc\"},\"rootUri\":");
        sb_q(&p, uri);
        sb_s(&p, ",\"capabilities\":{\"offsetEncoding\":[\"utf-8\"],\"general\":{\"positionEncodings\":[\"utf-8\"]},"
                 "\"textDocument\":{\"publishDiagnostics\":{},\"hover\":{\"contentFormat\":[\"plaintext\"]},"
                 "\"completion\":{\"completionItem\":{\"snippetSupport\":true}},"
                 "\"definition\":{},\"references\":{},\"rename\":{},\"formatting\":{},\"inlayHint\":{}}}}");
        request("initialize", p.p, K_INIT);
        free(p.p);
        free(uri);
        return 1;
}

/* ---------- parameter-name hints ---------- */

static void request_hints(int ci)
{
        Doc *dc = &docs[ci];
        char *p, ex[200];
        int y = ed_y(), r = ed_rows(), y0, y1;
        if (!hints_on) return;
        if (dc->hsent && dc->hmod == ed_modcount() && (ed_lines() <= 4001 || abs(y - dc->hy) <= r)) return;
        y0 = 0;                                 /* every call in the file ... */
        y1 = ed_lines() - 1;
        if (y1 > 4000) {                        /* ... unless it is huge */
                y0 = y - 2 * r;
                y1 = y + 2 * r;
                if (y0 < 0) y0 = 0;
                if (y1 > ed_lines() - 1) y1 = ed_lines() - 1;
        }
        snprintf(ex, sizeof ex, ",\"range\":{\"start\":{\"line\":%d,\"character\":0},"
                 "\"end\":{\"line\":%d,\"character\":%d}}", y0, y1, ed_line_len(y1));
        p = doc_params(dc->path, ex);
        request("textDocument/inlayHint", p, K_HINTS);
        free(p);
        dc->hsent = 1;
        dc->hmod = ed_modcount();
        dc->hy = y;
}

/* ---------- idle: start, sync, highlight, show diagnostic ---------- */

static void idle(void)
{
        char p[pmax], m[300];
        int ci, y, x, k;
        const char *e;

        if (!spid && !tried && cur_path(p, sizeof p) && is_clike(p)) {
                e = getenv("EMC_LSP");
                tried = 1;
                if (!e || strcmp(e, "0")) server_start();
                return;
        }
        if (!ready) return;
        flush_out();
        if (ed_buf_count() != nbufs_seen) {
                nbufs_seen = ed_buf_count();
                prune_docs();
        }
        sync_doc();
        ci = cur_doc();
        if (ci >= 0) maybe_autoformat();
        if (ci != hl_doc || hl_gen != diag_gen) rehighlight(ci);
        if (ci < 0) return;
        request_hints(ci);
        y = ed_y();
        x = ed_x();
        k = diag_at(&docs[ci], y, x);
        if (k < 0) { last_y = y; last_x = x; shown[0] = 0; return; }
        snprintf(m, sizeof m, "%s: %s", sev_name(docs[ci].diag[k].sev), docs[ci].diag[k].msg);
        if (y == last_y && x == last_x && !strcmp(m, shown)) return;
        last_y = y;
        last_x = x;
        snprintf(shown, sizeof shown, "%s", m);
        ed_msg(m);
}

/* ---------- commands ---------- */

static int ensure(void)
{
        char p[pmax];
        if (!cur_path(p, sizeof p) || !is_clike(p)) { ed_msg("lsp: not a C/C++ file buffer"); return 0; }
        if (!spid) {
                if (server_start()) ed_msg("lsp: starting clangd, try again in a moment");
                return 0;
        }
        if (!ready) { ed_msg("lsp: clangd is still starting"); return 0; }
        sync_doc();
        return 1;
}

static void simple(const char *method, int kind, const char *extra)
{
        char *p;
        if (!ensure()) return;
        p = pos_params(extra);
        request(method, p, kind);
        free(p);
}

static void lsp_def(void) { simple("textDocument/definition", K_DEF, NULL); }
static void lsp_hover(void) { simple("textDocument/hover", K_HOVER, NULL); }
static void lsp_hover_buf(void) { simple("textDocument/hover", K_HOVERBUF, NULL); }
static void lsp_refs(void) { simple("textDocument/references", K_REFS, ",\"context\":{\"includeDeclaration\":true}"); }
static void lsp_complete(void) { simple("textDocument/completion", K_COMP, NULL); }

/* TAB: complete when a name, '.', '->' or '::' is right before the cursor
 * and clangd is up; in every other case TAB does what it always did. */
static void lsp_tab(void)
{
        const char *ln = ed_line(ed_y());
        char p[pmax];
        int x = ed_x(), c, want;

        if (ready && x > 0 && cur_path(p, sizeof p) && is_clike(p)) {
                c = (unsigned char)ln[x - 1];
                want = is_word(c) || c == '.' ||
                       (c == '>' && x > 1 && ln[x - 2] == '-') ||
                       (c == ':' && x > 1 && ln[x - 2] == ':');
                if (want) { lsp_complete(); return; }
        }
        if (!ed_call("insert-tab")) ed_insert("\t");
}

static void lsp_rename(void)
{
        char nm[256];
        SB ex;
        if (!ensure()) return;
        if (!ed_prompt("rename to: ", nm, sizeof nm) || !nm[0]) return;
        memset(&ex, 0, sizeof ex);
        sb_s(&ex, ",\"newName\":");
        sb_q(&ex, nm);
        simple("textDocument/rename", K_RENAME, ex.p);
        free(ex.p);
}

static void lsp_format(void)
{
        if (!ensure()) return;
        send_format(K_FORMAT);
}

static void lsp_autoformat_cmd(void)
{
        autoformat_enabled();
        autoformat_on = !autoformat_on;
        ed_msg(autoformat_on ? "lsp: autoformat enabled" : "lsp: autoformat disabled");
}

static void lsp_diagnostics(void)
{
        SB b;
        char rel[pmax], m[pmax + 400];
        int i, k, total = 0;
        memset(&b, 0, sizeof b);
        for (i = 0; i < ndocs; i++) {
                rel_path(docs[i].path, rel, sizeof rel);
                for (k = 0; k < docs[i].ndiag; k++) {
                        Diag *g = &docs[i].diag[k];
                        snprintf(m, sizeof m, "%s:%d:%d: %s: %s\n", rel, g->y0 + 1, g->x0 + 1, sev_name(g->sev), g->msg);
                        sb_s(&b, m);
                        total++;
                }
        }
        if (!total) { ed_msg("lsp: no diagnostics"); free(b.p); return; }
        ed_buf_set("*diagnostics*", sb_str(&b));
        ed_show("*diagnostics*");
        snprintf(m, sizeof m, "lsp: %d diagnostics (C-x o, then M-RET to visit)", total);
        ed_msg(m);
        free(b.p);
}

static void next_diag(int dir)
{
        int ci = cur_doc(), k, best = -1, y = ed_y(), x = ed_x();
        Doc *dc;
        long cur, v, bv = 0;
        char m[300];

        if (ci < 0) { ed_msg("lsp: no diagnostics here"); return; }
        dc = &docs[ci];
        if (!dc->ndiag) { ed_msg("lsp: no diagnostics here"); return; }
        cur = (long)y * 100000 + x;
        for (k = 0; k < dc->ndiag; k++) {
                v = (long)dc->diag[k].y0 * 100000 + dc->diag[k].x0;
                if (dir > 0 ? v > cur : v < cur) {
                        if (best < 0 || (dir > 0 ? v < bv : v > bv)) { best = k; bv = v; }
                }
        }
        if (best < 0)
                for (k = 0; k < dc->ndiag; k++) {
                        v = (long)dc->diag[k].y0 * 100000 + dc->diag[k].x0;
                        if (best < 0 || (dir > 0 ? v < bv : v > bv)) { best = k; bv = v; }
                }
        ed_goto(dc->diag[best].y0, dc->diag[best].x0);
        snprintf(m, sizeof m, "%s: %s", sev_name(dc->diag[best].sev), dc->diag[best].msg);
        ed_msg(m);
}

static void lsp_next(void) { next_diag(1); }
static void lsp_prev(void) { next_diag(-1); }

static void lsp_start(void)
{
        if (spid) { ed_msg("lsp: already running"); return; }
        tried = 0;
        if (server_start()) ed_msg("lsp: starting clangd...");
}

static void lsp_stop(void)
{
        if (!spid) { ed_msg("lsp: not running"); return; }
        server_gone("lsp: stopped");
        tried = 1;
}

static void lsp_restart(void)
{
        if (spid) server_gone("lsp: restarting");
        tried = 0;
        if (server_start()) ed_msg("lsp: restarting clangd...");
}

static void lsp_hints(void)
{
        int i;
        hints_on = !hints_on;
        for (i = 0; i < ndocs; i++) docs[i].hsent = 0;
        if (!hints_on) ed_virt_clear(HTAG);
        ed_msg(hints_on ? "lsp: parameter hints on" : "lsp: parameter hints off");
}

static void lsp_status(void)
{
        char m[200];
        int ci = cur_doc();
        snprintf(m, sizeof m, "lsp: %s, %d doc(s), %d diag(s), hints=%s/%d, autoformat=%s",
                 ready ? "ready" : spid ? "starting" : "stopped",
                 ndocs, ci >= 0 ? docs[ci].ndiag : 0, hints_on ? "on" : "off", nhints,
                 autoformat_enabled() ? "on" : "off");
        ed_msg(m);
}

void init(void)
{
        pmax = ed_get_max_path_length();
        if (getenv("EMC_HINTS") && !strcmp(getenv("EMC_HINTS"), "0")) hints_on = 0;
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
        ed_idle(idle);
}
