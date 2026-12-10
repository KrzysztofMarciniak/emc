/* info.c - small commands built on the UTF-8 and JSON calls.
 *   C-x =          what-cursor-position   character, code point, bytes, column
 *   automatic      the same line is shown when idle in markdown / text files
 *                  (M-x auto-cursor-info toggles it)
 *   M-x json-format   pretty-print the buffer (or the region when a mark is
 * set) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "emc.h"

/* "'é'  U+00E9  2 bytes  width 1  line 3  col 5  byte 12" for the character
 * under the cursor */
static void describe(char* m, int msz) {
        int y = ed_y(), x = ed_x(), cp = ed_char_at(y, x),
            n = ed_char_len(y, x);
        char c[8];

        if (n == 0) {
                snprintf(m, (size_t)msz, "end of line %d  col %d  byte %d",
                         y + 1, ed_col(y, x) + 1, x);
        } else if (cp < 0) {
                snprintf(m, (size_t)msz,
                         "invalid byte 0x%02X  line %d  col %d  byte %d",
                         (unsigned char)ed_line(y)[x], y + 1, ed_col(y, x) + 1,
                         x);
        } else {
                memcpy(c, ed_line(y) + x, (size_t)n);
                c[n] = 0;
                if (cp < 32 || cp == 127) strcpy(c, "^");
                snprintf(m, (size_t)msz,
                         "'%s'  U+%04X  %d byte%s  width %d  line %d  col %d  "
                         "byte %d",
                         c, cp, n, n == 1 ? "" : "s", ed_cp_width(cp), y + 1,
                         ed_col(y, x) + 1, x);
        }
}

static void what_pos(void) {
        char m[200];
        describe(m, sizeof m);
        ed_msg(m);
}

/* ---- automatic: shown whenever the editor is idle in a text file ---- */

static int auto_on = 1;

static int ext_is(const char* ext, const char* list) {
        char w[16];
        const char* p = list;
        int n;
        while (*p) {
                for (n = 0; p[n] && p[n] != ' '; n++);
                if (n < (int)sizeof w) {
                        memcpy(w, p, (size_t)n);
                        w[n] = 0;
                        if (!strcasecmp(ext, w)) return 1;
                }
                p += n;
                while (*p == ' ') p++;
        }
        return 0;
}

/* markdown, plain text and other prose; also README / LICENSE style files
 * without an extension. code and the *buffers* without a file are not. */
static int is_text_file(void) {
        const char* f    = ed_file();
        const char* base = strrchr(f, '/');
        const char* dot;
        const char* p;

        if (!*f) return 0;
        base = base ? base + 1 : f;
        dot  = strrchr(base, '.');
        if (dot && dot != base)
                return ext_is(dot + 1,
                              "md markdown mdown mkd txt text rst org tex adoc "
                              "asciidoc log");
        for (p = base; *p; p++) /* no extension: README, LICENSE, NOTES ... */
                if (*p >= 'a' && *p <= 'z') return 0;
        return 1;
}

/* runs when no key arrived for a moment. only fills an empty message line, so
 * "saved", search results and errors are never covered; the next key clears
 * the line and the next pause shows it again. */
static void auto_info(void) {
        char m[200];
        if (!auto_on || !is_text_file() || ed_msg_text()[0]) return;
        describe(m, sizeof m);
        ed_msg(m);
}

static void toggle_auto(void) {
        auto_on = !auto_on;
        ed_msg(auto_on ? "cursor info on in text files" : "cursor info off");
}

static void indent(EdSb* b, int d) {
        int i;
        for (i = 0; i < d; i++) ed_sb_s(b, "  ");
}

/* a JSON string with quotes and escapes, through the writer */
static void quoted(EdSb* b, const char* s) {
        EdJw* w = ed_jw_new();
        char* q;
        ed_jw_str(w, s);
        q = ed_jw_done(w);
        ed_sb_s(b, q);
        free(q);
}

static void emit(EdSb* b, EdJson* j, int d) {
        int i, n = ed_json_len(j);
        double v;

        switch (ed_json_type(j)) {
                case ED_JNULL:
                        ed_sb_s(b, "null");
                        break;
                case ED_JBOOL:
                        ed_sb_s(b, ed_json_bool(j, 0) ? "true" : "false");
                        break;
                case ED_JNUM:
                        v = ed_json_num(j, 0);
                        if (v == (double)(long)v && v < 1e15 && v > -1e15)
                                ed_sb_fmt(b, "%ld", (long)v);
                        else
                                ed_sb_fmt(b, "%.17g", v);
                        break;
                case ED_JSTR:
                        quoted(b, ed_json_str(j, ""));
                        break;
                case ED_JARR:
                case ED_JOBJ:
                        if (n == 0) {
                                ed_sb_s(b, ed_json_type(j) == ED_JARR ? "[]"
                                                                      : "{}");
                                break;
                        }
                        ed_sb_s(b, ed_json_type(j) == ED_JARR ? "[\n" : "{\n");
                        for (i = 0; i < n; i++) {
                                indent(b, d + 1);
                                if (ed_json_type(j) == ED_JOBJ) {
                                        quoted(b, ed_json_key(j, i));
                                        ed_sb_s(b, ": ");
                                }
                                emit(b, ed_json_at(j, i), d + 1);
                                ed_sb_s(b, i < n - 1 ? ",\n" : "\n");
                        }
                        indent(b, d);
                        ed_sb_s(b, ed_json_type(j) == ED_JARR ? "]" : "}");
                        break;
        }
}

/* line / column of a byte offset in text */
static void at_offset(const char* t, int off, int* y, int* x) {
        int i, ly = 0, lx = 0;
        for (i = 0; i < off && t[i]; i++) {
                if (t[i] == '\n') {
                        ly++;
                        lx = 0;
                } else
                        lx++;
        }
        *y = ly;
        *x = lx;
}

static void json_format(void) {
        int y1 = ed_mark_y(), x1 = ed_mark_x(), y2 = ed_y(), x2 = ed_x(),
            whole = (y1 < 0), off, y, x;
        char err[160], *t, *p;
        EdJson* j;
        EdSb* b;

        t = whole ? ed_text() : ed_range(y1, x1, y2, x2);
        j = ed_json_parse(t, -1, err, sizeof err);
        if (!j) {
                p   = strstr(err, "offset ");
                off = p ? atoi(p + 7) : 0;
                if (whole) { /* put the cursor on the error */
                        at_offset(t, off, &y, &x);
                        ed_goto(y, x);
                }
                ed_msg(err);
                free(t);
                return;
        }
        b = ed_sb_new();
        emit(b, j, 0);
        if (whole) {
                ed_clear();
                ed_insert(ed_sb_str(b));
                ed_goto(0, 0);
        } else {
                ed_replace(y1, x1, y2, x2, ed_sb_str(b));
                ed_mark_clear();
        }
        ed_msg("json formatted");
        ed_sb_free(b);
        ed_json_free(j);
        free(t);
}

void init(void) {
        ed_bind(CX('='), what_pos);
        ed_defun("what-cursor-position", what_pos);
        ed_defun("auto-cursor-info", toggle_auto);
        ed_idle(auto_info);
        ed_defun("json-format", json_format);
}
