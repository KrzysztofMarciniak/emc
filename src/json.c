/* json.c - JSON parser and writer behind the ed_json_* / ed_jw_* calls.
 * no globals: safe on any thread. strict RFC 8259, limits: depth 64, input
 * 16 MB, 2M values. \u0000 and lone surrogates become U+FFFD. */
#include "json.h"

#include <stdarg.h>

typedef struct {
        const char *p, *e;
        JChunk* ar;
        int depth;
        long nodes;
        const char* fail;
} JP;

static void* ja(JP* j, size_t n) {
        JChunk* c = j->ar;
        char* p;
        n = (n + 7) & ~(size_t)7;
        if (!c || c->cap - c->used < n) {
                size_t cap = n > 16384 ? n : 16384;
                c          = (JChunk*)malloc(sizeof *c + cap);
                if (!c) {
                        j->fail = "out of memory";
                        return NULL;
                }
                c->next = j->ar;
                c->used = 0;
                c->cap  = cap;
                j->ar   = c;
        }
        p = (char*)(c + 1) + c->used;
        c->used += n;
        return p;
}

static EdJson* mk(JP* j, int t) {
        EdJson* v;
        if (++j->nodes > JMAXNODES) {
                j->fail = "too many values";
                return NULL;
        }
        v = (EdJson*)ja(j, sizeof *v);
        if (!v) return NULL;
        memset(v, 0, sizeof *v);
        v->t = t;
        return v;
}

static void ws(JP* j) {
        while (j->p < j->e && (*j->p == ' ' || *j->p == '\n' || *j->p == '\r' ||
                               *j->p == '\t'))
                j->p++;
}

static int hex4(const char* p, const char* e) {
        int i, v = 0, c;
        if (e - p < 4) return -1;
        for (i = 0; i < 4; i++) {
                c = (unsigned char)p[i];
                v <<= 4;
                if (c >= '0' && c <= '9')
                        v |= c - '0';
                else if (c >= 'a' && c <= 'f')
                        v |= c - 'a' + 10;
                else if (c >= 'A' && c <= 'F')
                        v |= c - 'A' + 10;
                else
                        return -1;
        }
        return v;
}

/* j->p is just after the opening quote. returns the decoded string in the arena
 */
static const char* jstr(JP* j) {
        const char *q = j->p, *s;
        char *out, *o;
        int u, lo, k;

        for (; q < j->e && *q != '"'; q++) {
                if ((unsigned char)*q < 0x20) {
                        j->fail = "control character in string";
                        return NULL;
                }
                if (*q == '\\') {
                        q++;
                        if (q >= j->e) break;
                }
        }
        if (q >= j->e) {
                j->fail = "unterminated string";
                return NULL;
        }
        out = o =
            (char*)ja(j, (size_t)(q - j->p) + 1); /* decoded is never longer */
        if (!out) return NULL;
        for (s = j->p; s < q; s++) {
                if (*s != '\\') {
                        *o++ = *s;
                        continue;
                }
                s++;
                switch (*s) {
                        case '"':
                                *o++ = '"';
                                break;
                        case '\\':
                                *o++ = '\\';
                                break;
                        case '/':
                                *o++ = '/';
                                break;
                        case 'b':
                                *o++ = '\b';
                                break;
                        case 'f':
                                *o++ = '\f';
                                break;
                        case 'n':
                                *o++ = '\n';
                                break;
                        case 'r':
                                *o++ = '\r';
                                break;
                        case 't':
                                *o++ = '\t';
                                break;
                        case 'u':
                                u = hex4(s + 1, q);
                                if (u < 0) {
                                        j->fail = "bad \\u escape";
                                        return NULL;
                                }
                                s += 4;
                                if (u >= 0xD800 && u < 0xDC00) {
                                        lo = (s + 6 < q + 0 && s[1] == '\\' &&
                                              s[2] == 'u')
                                                 ? hex4(s + 3, q)
                                                 : -1;
                                        if (lo >= 0xDC00 && lo < 0xE000) {
                                                u = 0x10000 +
                                                    ((u - 0xD800) << 10) +
                                                    (lo - 0xDC00);
                                                s += 6;
                                        } else
                                                u = 0xFFFD;
                                } else if ((u >= 0xDC00 && u < 0xE000) ||
                                           u == 0)
                                        u = 0xFFFD;
                                k = u8_enc(u, o);
                                o += k;
                                break;
                        default:
                                j->fail = "bad escape";
                                return NULL;
                }
        }
        *o   = 0;
        j->p = q + 1;
        return out;
}

static EdJson* val(JP* j);

static EdJson* num(JP* j) {
        const char* s = j->p;
        char t[64];
        int isint = 1, n;
        EdJson* v;

        if (j->p < j->e && *j->p == '-') j->p++;
        if (j->p < j->e && *j->p == '0')
                j->p++;
        else if (j->p < j->e && *j->p >= '1' && *j->p <= '9') {
                while (j->p < j->e && *j->p >= '0' && *j->p <= '9') j->p++;
        } else {
                j->fail = "bad number";
                return NULL;
        }
        if (j->p < j->e && *j->p == '.') {
                isint = 0;
                j->p++;
                if (j->p >= j->e || *j->p < '0' || *j->p > '9') {
                        j->fail = "bad number";
                        return NULL;
                }
                while (j->p < j->e && *j->p >= '0' && *j->p <= '9') j->p++;
        }
        if (j->p < j->e && (*j->p == 'e' || *j->p == 'E')) {
                isint = 0;
                j->p++;
                if (j->p < j->e && (*j->p == '+' || *j->p == '-')) j->p++;
                if (j->p >= j->e || *j->p < '0' || *j->p > '9') {
                        j->fail = "bad number";
                        return NULL;
                }
                while (j->p < j->e && *j->p >= '0' && *j->p <= '9') j->p++;
        }
        n = (int)(j->p - s);
        if (n >= (int)sizeof t) {
                j->fail = "number too long";
                return NULL;
        }
        memcpy(t, s, (size_t)n);
        t[n] = 0;
        v    = mk(j, ED_JNUM);
        if (!v) return NULL;
        v->num = strtod(t, NULL);
        if (isint && n <= 18) {
                v->isint = 1;
                v->i     = strtol(t, NULL, 10);
        } else
                v->i = (v->num >= 2147483647.0 * 4294967296.0)
                           ? 0x7fffffffffffffffL
                       : (v->num <= -2147483647.0 * 4294967296.0)
                           ? -0x7fffffffffffffffL
                           : (long)v->num;
        return v;
}

static int lit(JP* j, const char* w) {
        size_t n = strlen(w);
        if ((size_t)(j->e - j->p) >= n && !memcmp(j->p, w, n)) {
                j->p += n;
                return 1;
        }
        return 0;
}

static EdJson* container(JP* j, int obj) {
        EdJson *v = mk(j, obj ? ED_JOBJ : ED_JARR), *c, **tv = NULL;
        const char **tk = NULL, *key;
        int n = 0, cap = 0;
        char close = obj ? '}' : ']';

        if (!v) return NULL;
        if (++j->depth > JMAXDEPTH) {
                j->fail = "nesting too deep";
                return NULL;
        }
        ws(j);
        if (j->p < j->e && *j->p == close) {
                j->p++;
                j->depth--;
                return v;
        }
        for (;;) {
                key = NULL;
                ws(j);
                if (obj) {
                        if (j->p >= j->e || *j->p != '"') {
                                j->fail = "expected a key";
                                goto bad;
                        }
                        j->p++;
                        key = jstr(j);
                        if (!key) goto bad;
                        ws(j);
                        if (j->p >= j->e || *j->p != ':') {
                                j->fail = "expected ':'";
                                goto bad;
                        }
                        j->p++;
                }
                c = val(j);
                if (!c) goto bad;
                if (n == cap) {
                        cap = cap ? cap * 2 : 8;
                        tv  = (EdJson**)realloc(tv, sizeof *tv * (size_t)cap);
                        if (obj)
                                tk = (const char**)realloc(
                                    tk, sizeof *tk * (size_t)cap);
                        if (!tv || (obj && !tk)) {
                                j->fail = "out of memory";
                                goto bad;
                        }
                }
                tv[n] = c;
                if (obj) tk[n] = key;
                n++;
                ws(j);
                if (j->p < j->e && *j->p == ',') {
                        j->p++;
                        continue;
                }
                if (j->p < j->e && *j->p == close) {
                        j->p++;
                        break;
                }
                j->fail = obj ? "expected ',' or '}'" : "expected ',' or ']'";
                goto bad;
        }
        v->v = (EdJson**)ja(j, sizeof *tv * (size_t)n);
        if (obj) v->k = (const char**)ja(j, sizeof *tk * (size_t)n);
        if (!v->v || (obj && !v->k)) goto bad;
        memcpy(v->v, tv, sizeof *tv * (size_t)n);
        if (obj) memcpy(v->k, tk, sizeof *tk * (size_t)n);
        v->n = n;
        free(tv);
        free(tk);
        j->depth--;
        return v;
bad:
        free(tv);
        free(tk);
        return NULL;
}

static EdJson* val(JP* j) {
        EdJson* v;
        ws(j);
        if (j->p >= j->e) {
                j->fail = "unexpected end";
                return NULL;
        }
        switch (*j->p) {
                case '{':
                        j->p++;
                        return container(j, 1);
                case '[':
                        j->p++;
                        return container(j, 0);
                case '"':
                        j->p++;
                        v = mk(j, ED_JSTR);
                        if (!v) return NULL;
                        v->s = jstr(j);
                        if (!v->s) return NULL;
                        v->n = (int)strlen(v->s);
                        return v;
                case 't':
                        if (!lit(j, "true")) break;
                        v = mk(j, ED_JBOOL);
                        if (v) v->i = 1;
                        return v;
                case 'f':
                        if (!lit(j, "false")) break;
                        return mk(j, ED_JBOOL);
                case 'n':
                        if (!lit(j, "null")) break;
                        return mk(j, ED_JNULL);
                default:
                        if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9'))
                                return num(j);
        }
        j->fail = "unexpected character";
        return NULL;
}

EdJson* json_parse_buf(const char* s, size_t n, char* err, int errsz) {
        JP j;
        EdJson* v;
        JChunk *c, *nx;

        if (err && errsz > 0) err[0] = 0;
        if (!s || n == 0) {
                if (err) snprintf(err, (size_t)errsz, "empty input");
                return NULL;
        }
        if (n > (size_t)JMAXBYTES) {
                if (err) snprintf(err, (size_t)errsz, "input too large");
                return NULL;
        }
        memset(&j, 0, sizeof j);
        j.p = s;
        j.e = s + n;
        v   = val(&j);
        if (v) {
                ws(&j);
                if (j.p != j.e) {
                        j.fail = "trailing data";
                        v      = NULL;
                }
        }
        if (!v) {
                if (err && errsz > 0)
                        snprintf(err, (size_t)errsz, "%s at offset %d",
                                 j.fail ? j.fail : "error", (int)(j.p - s));
                for (c = j.ar; c; c = nx) {
                        nx = c->next;
                        free(c);
                }
                return NULL;
        }
        v->root  = 1;
        v->arena = j.ar;
        return v;
}

/* ---------- writer ---------- */

void json_quote(Buf* b, const char* s) {
        static const char hx[] = "0123456789abcdef";
        int j = 0, n = (int)strlen(s), l, cp;
        char t[8];

        bc(b, '"');
        while (j < n) {
                l = u8_dec(s + j, s + n, &cp);
                if (cp < 0) {
                        bs(b, "\xEF\xBF\xBD");
                        j += l;
                        continue;
                } /* invalid UTF-8 -> U+FFFD */
                if (cp == '"')
                        bs(b, "\\\"");
                else if (cp == '\\')
                        bs(b, "\\\\");
                else if (cp == '\n')
                        bs(b, "\\n");
                else if (cp == '\r')
                        bs(b, "\\r");
                else if (cp == '\t')
                        bs(b, "\\t");
                else if (cp == '\b')
                        bs(b, "\\b");
                else if (cp == '\f')
                        bs(b, "\\f");
                else if (cp < 32) {
                        t[0] = '\\';
                        t[1] = 'u';
                        t[2] = '0';
                        t[3] = '0';
                        t[4] = hx[cp >> 4];
                        t[5] = hx[cp & 15];
                        bput(b, t, 6);
                } else
                        bput(b, s + j, l);
                j += l;
        }
        bc(b, '"');
}

/* called before every value: writes the comma, and checks a key came first in
 * an object */
void json_value(EdJw* w) {
        if (w->err) return;
        if (w->depth == 0) {
                if (w->b.n) w->err = 1; /* a second top-level value */
                return;
        }
        if (w->ctx[w->depth - 1] == 'o') {
                if (!w->key) {
                        w->err = 1;
                        return;
                }
                w->key = 0;
        } else if (w->cnt[w->depth - 1])
                bc(&w->b, ',');
        w->cnt[w->depth - 1]++;
}
