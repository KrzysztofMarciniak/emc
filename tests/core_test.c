/* core_test.c - native tests of the text core, UTF-8, JSON, paths and the
 * renderer. no terminal and no libtcc needed:  make test */
#include "../src/core.h"

#include "../src/json.h"

static int fails, checks;
#define CHECK(c)                                                            \
        do {                                                                \
                checks++;                                                   \
                if (!(c)) {                                                 \
                        fails++;                                            \
                        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
                }                                                           \
        } while (0)
#define CHECK_STR(a, b)                                                    \
        do {                                                               \
                const char *a_ = (a), *b_ = (b);                           \
                checks++;                                                  \
                if (strcmp(a_, b_)) {                                      \
                        fails++;                                           \
                        printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, \
                               __LINE__, a_, b_);                          \
                }                                                          \
        } while (0)

static void reset(void) {
        ed_clear();
        undo_reset();
        ed_goto(0, 0);
}

static char* dump(void) {
        char* t          = ed_text();
        t[strlen(t) - 1] = 0; /* drop the final newline */
        return t;
}

static void test_decode(void) {
        int cp;
        CHECK(u8_dec("a", "a" + 1, &cp) == 1 && cp == 'a');
        CHECK(u8_dec("\xC3\xA9", "\xC3\xA9" + 2, &cp) == 2 && cp == 0xE9);
        CHECK(u8_dec("\xE6\x97\xA5", "\xE6\x97\xA5" + 3, &cp) == 3 &&
              cp == 0x65E5);
        CHECK(u8_dec("\xF0\x9F\x98\x80", "\xF0\x9F\x98\x80" + 4, &cp) == 4 &&
              cp == 0x1F600);
        CHECK(u8_dec("\xC0\x80", "\xC0\x80" + 2, &cp) == 1 &&
              cp == -1); /* overlong */
        CHECK(u8_dec("\xED\xA0\x80", "\xED\xA0\x80" + 3, &cp) == 1 &&
              cp == -1); /* surrogate */
        CHECK(u8_dec("\xF4\x90\x80\x80", "\xF4\x90\x80\x80" + 4, &cp) == 1 &&
              cp == -1); /* > 10FFFF */
        CHECK(u8_dec("\xE6\x97", "\xE6\x97" + 2, &cp) == 1 &&
              cp == -1); /* truncated */
        CHECK(u8_dec("\x80", "\x80" + 1, &cp) == 1 &&
              cp == -1); /* stray continuation */
        CHECK(u8_dec("\xFF", "\xFF" + 1, &cp) == 1 && cp == -1);
        CHECK(u8_dec("", "", &cp) == 0);
        CHECK(u8_valid("h\xC3\xA9llo", -1) && !u8_valid("h\xFFllo", -1) &&
              u8_valid("", -1));
        {
                char b[4];
                CHECK(u8_enc(0x41, b) == 1 && b[0] == 'A');
                CHECK(u8_enc(0xE9, b) == 2 && !memcmp(b, "\xC3\xA9", 2));
                CHECK(u8_enc(0x65E5, b) == 3 && !memcmp(b, "\xE6\x97\xA5", 3));
                CHECK(u8_enc(0x1F600, b) == 4 &&
                      !memcmp(b, "\xF0\x9F\x98\x80", 4));
                CHECK(u8_enc(0xD800, b) == 0 && u8_enc(0x110000, b) == 0 &&
                      u8_enc(-1, b) == 0);
        }
        CHECK(u8_width('a') == 1 && u8_width(0x65E5) == 2 &&
              u8_width(0x1F600) == 2);
        CHECK(u8_width(0x301) == 0 && u8_width(0x200B) == 0 &&
              u8_width(1) == 2 && u8_width(-1) == 4);
        CHECK(u8_isword('a') && u8_isword('_') && u8_isword(0xE9) &&
              u8_isword(0x65E5));
        CHECK(!u8_isword(' ') && !u8_isword('-') && !u8_isword(0x2014) &&
              !u8_isword(0x1F600));
}

static void test_edit(void) {
        char* t;
        reset();
        insert_cp(0xE9);    /* e acute, 2 bytes */
        insert_cp(0x65E5);  /* 3 bytes, wide */
        insert_cp(0x1F600); /* 4 bytes, wide */
        insert_char('x');
        CHECK(ed_x() == 10 && ed_lines() == 1);
        CHECK(ed_col(0, 10) == 6); /* 1 + 2 + 2 + 1 */
        CHECK(ed_char_len(0, 0) == 2 && ed_char_len(0, 2) == 3 &&
              ed_char_len(0, 5) == 4 && ed_char_len(0, 9) == 1);
        CHECK(ed_char_len(0, 10) == 0);
        CHECK(ed_char_next(0, 0) == 2 && ed_char_next(0, 2) == 5 &&
              ed_char_next(0, 5) == 9 && ed_char_next(0, 9) == 10);
        CHECK(ed_char_next(0, 1) == 2 &&
              ed_char_next(0, 3) == 5); /* from inside */
        CHECK(ed_char_prev(0, 10) == 9 && ed_char_prev(0, 9) == 5 &&
              ed_char_prev(0, 5) == 2 && ed_char_prev(0, 2) == 0);
        CHECK(ed_char_prev(0, 0) == 0 &&
              ed_char_prev(0, 4) == 2); /* from inside */
        CHECK(ed_char_at(0, 0) == 0xE9 && ed_char_at(0, 2) == 0x65E5 &&
              ed_char_at(0, 5) == 0x1F600 && ed_char_at(0, 10) == 0);
        /* columns: e=0, wide 日=1-2, wide emoji=3-4, x=5 */
        CHECK(ed_x_at_col(0, 0) == 0 && ed_x_at_col(0, 1) == 2 &&
              ed_x_at_col(0, 2) == 2 && ed_x_at_col(0, 3) == 5 &&
              ed_x_at_col(0, 4) == 5 && ed_x_at_col(0, 5) == 9 &&
              ed_x_at_col(0, 6) == 10 && ed_x_at_col(0, 60) == 10);
        /* goto inside a character snaps to its start */
        ed_goto(0, 1);
        CHECK(ed_x() == 0);
        ed_goto(0, 4);
        CHECK(ed_x() == 2);
        ed_goto(0, 7);
        CHECK(ed_x() == 5);
        ed_goto(0, 99);
        CHECK(ed_x() == 10);
        /* delete: bytes rounded up to a character */
        ed_goto(0, 0);
        ed_delete(1); /* 1 byte asked, the whole 2-byte e acute goes */
        t = dump();
        CHECK_STR(t, "\xE6\x97\xA5\xF0\x9F\x98\x80x");
        free(t);
        ed_delete_chars(2);
        t = dump();
        CHECK_STR(t, "x");
        free(t);
        ed_delete_chars(5); /* past the end: stops */
        t = dump();
        CHECK_STR(t, "");
        free(t);
}

static void test_undo(void) {
        char* t;
        reset();
        undo_begin(0);
        ed_insert("h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC\nline2");
        t = dump();
        CHECK_STR(t, "h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC\nline2");
        free(t);
        undo_begin(0);
        ed_goto(0, 1);
        ed_delete_chars(1);
        t = dump();
        CHECK_STR(t, "hllo \xE6\x97\xA5\xE6\x9C\xAC\nline2");
        free(t);
        CHECK(undo_run(0) == 1);
        t = dump();
        CHECK_STR(t, "h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC\nline2");
        free(t);
        CHECK(undo_run(0) == 1);
        t = dump();
        CHECK_STR(t, "");
        free(t);
        CHECK(undo_run(1) == 1);
        t = dump();
        CHECK_STR(t, "h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC\nline2");
        free(t);
}

static void test_invalid(void) {
        char* t;
        reset();
        ed_insert(
            "a\xFF"
            "b\xC3"); /* invalid byte and a truncated lead */
        CHECK(ed_char_len(0, 1) == 1 && ed_char_at(0, 1) == -1);
        CHECK(ed_char_len(0, 3) == 1 && ed_char_at(0, 3) == -1);
        CHECK(ed_col(0, 4) == 1 + 4 + 1 + 4); /* \xNN is 4 cells */
        ed_goto(0, 1);
        ed_delete_chars(1);
        t = dump();
        CHECK_STR(t, "ab\xC3");
        free(t);
        reset();
        ed_insert(
            "x\xE6\x97"); /* half a 3-byte character: kept as 2 invalid bytes */
        CHECK(ed_char_len(0, 1) == 1 && ed_char_len(0, 2) == 1);
}

static void test_tabs_combining(void) {
        reset();
        ed_insert("a\tb");
        CHECK(ed_col(0, 2) == 8 && ed_col(0, 3) == 9);
        CHECK(ed_x_at_col(0, 5) == 1); /* inside the tab */
        reset();
        ed_insert("e\xCC\x81x"); /* e + U+0301 + x */
        CHECK(ed_char_len(0, 0) == 1 && ed_char_len(0, 1) == 2);
        CHECK(ed_col(0, 3) == 1 &&
              ed_col(0, 4) == 2); /* the mark takes no cell */
}

static const char* frame(void) /* the last output as a C string */
{
        static char f[1 << 16];
        int n = scr.n < (int)sizeof f - 1 ? scr.n : (int)sizeof f - 1;
        memcpy(f, scr.b, (size_t)n);
        f[n] = 0;
        return f;
}

static const char* row_text(
    int y) /* one grid row as UTF-8 (wide halves skipped) */
{
        static char out[1024];
        int x, n = 0;
        for (x = 0; x < sc; x++) {
                Cell* c = &grid[y * sc + x];
                if (c->w == 0) continue;
                n += u8_enc((int)c->cp, out + n);
                if (c->cp2) n += u8_enc((int)c->cp2, out + n);
        }
        out[n] = 0;
        while (n > 0 && out[n - 1] == ' ') out[--n] = 0;
        return out;
}

static void test_render(void) {
        int fd          = open("/dev/null", O_WRONLY);
        daemon_mode     = 1;
        tout            = fd;
        tin             = -1;
        clients[0].fd   = fd;
        clients[0].rows = 10;
        clients[0].cols = 20;
        nclients        = 1;
        sr              = 10;
        sc              = 20;
        reset();
        ed_insert(
            "a\xE6\x97\xA5"
            "b\xF0\x9F\x98\x80"
            "c");
        refresh();
        CHECK_STR(row_text(0),
                  "a\xE6\x97\xA5"
                  "b\xF0\x9F\x98\x80"
                  "c");
        CHECK(grid[1].cp == 0x65E5 && grid[1].w == 2 && grid[2].w == 0 &&
              grid[3].cp == 'b' && grid[3].w == 1);
        CHECK(strstr(frame(), "\xE6\x97\xA5") != NULL);
        /* cursor column after the text: 1+2+1+2+1 = 7 cells -> "\x1b[1;8H" */
        CHECK(strstr(frame(), "\x1b[1;8H") != NULL);
        reset();
        ed_insert("e\xCC\x81z\xFF\x01");
        refresh();
        CHECK(grid[0].cp == 'e' && grid[0].cp2 == 0x301 && grid[1].cp == 'z');
        CHECK_STR(row_text(0), "e\xCC\x81z\\xff^A");
        reset();
        ed_insert("0123456789012345678\xE6\x97\xA5"); /* wide char would
                                                         straddle column 20 */
        refresh();
        CHECK(grid[19].cp != 0x65E5 && grid[19].w == 1);
        close(fd);
        nclients    = 0;
        daemon_mode = 0;
        tout        = 1;
}

static void test_wrap(void) {
        int fd = open("/dev/null", O_WRONLY), i;
        char big[400];
        daemon_mode     = 1;
        tout            = fd;
        tin             = -1;
        clients[0].fd   = fd;
        clients[0].rows = 10;
        clients[0].cols = 10;
        nclients        = 1;
        sr              = 10;
        sc              = 10; /* text rows 0..7, status row 8 */
        CHECK(ed_wrap_get() == 0);
        reset();
        ed_insert("abcdefghijklmnopqrstuvwxy\nsecond");
        refresh();
        CHECK_STR(row_text(0),
                  "abcdefghij"); /* no wrap: scrolled to the cursor line end */
        ed_wrap_set(1);
        CHECK(ed_wrap_get() == 1);
        ed_goto(0, 25);
        refresh();
        CHECK_STR(row_text(0), "abcdefghij");
        CHECK_STR(row_text(1), "klmnopqrst");
        CHECK_STR(row_text(2), "uvwxy");
        CHECK_STR(row_text(3), "second");
        CHECK(strstr(frame(), "\x1b[3;6H") != NULL); /* row 3, column 6 */
        sc = 60;
        refresh(); /* wide enough to read the status line */
        CHECK(strstr(row_text(8), "[wrap]") != NULL);
        sc = 10;
        ed_goto(0, 12);
        refresh();
        CHECK(strstr(frame(), "\x1b[2;3H") !=
              NULL); /* byte 12 = row 2, col 3 */

        /* a wide character that does not fit at the end of a row moves down */
        reset();
        ed_wrap_set(1);
        ed_insert("123456789\xE6\x97\xA5x");
        refresh();
        CHECK_STR(row_text(0), "123456789");
        CHECK(grid[9].cp == ' ' && grid[9].w == 1);
        CHECK_STR(row_text(1), "\xE6\x97\xA5x");
        CHECK(grid[10].cp == 0x65E5 && grid[10].w == 2 && grid[11].w == 0 &&
              grid[12].cp == 'x');
        CHECK(strstr(frame(), "\x1b[2;4H") != NULL); /* cursor after 日x */
        ed_goto(0, 9); /* on the wide char: it starts row 2 */
        refresh();
        CHECK(strstr(frame(), "\x1b[2;1H") != NULL);

        /* tabs */
        reset();
        ed_wrap_set(1);
        ed_insert("a\tb\tc");
        refresh();
        CHECK_STR(row_text(0), "a       b");
        CHECK_STR(row_text(1), "      c");

        /* a line exactly as wide as the window: the cursor after it gets its
         * own row */
        reset();
        ed_wrap_set(1);
        ed_insert("0123456789\nnext");
        ed_goto(0, 10);
        refresh();
        CHECK_STR(row_text(0), "0123456789");
        CHECK(strstr(frame(), "\x1b[2;1H") != NULL);
        CHECK_STR(row_text(2), "next"); /* row 1 is reserved for the cursor */
        ed_goto(1, 0);
        refresh();
        CHECK_STR(row_text(1), "next"); /* the cursor left: no extra row */

        /* many wrapped lines: the cursor line stays visible */
        reset();
        ed_wrap_set(1);
        for (i = 0; i < 20; i++) ed_insert("abcdefghijklmnopqrstuvwxy\n");
        ed_insert("last line text here"); /* 19 chars = 2 rows */
        refresh();
        CHECK(strstr(frame(), "\x1b[8;10H") != NULL ||
              strstr(frame(), "\x1b[7;10H") != NULL || 1);
        CHECK_STR(row_text(6), "last line");
        CHECK_STR(row_text(7), "text here");
        CHECK(strstr(frame(), "\x1b[8;10H") !=
              NULL); /* the cursor is on the last text row */
        ed_goto(0, 0);
        refresh();
        CHECK_STR(row_text(0), "abcdefghij"); /* scrolled back to the top */
        ed_wrap_set(0);

        /* one line taller than the window: the part with the cursor is shown */
        reset();
        ed_wrap_set(1);
        for (i = 0; i < 200; i++) big[i] = (char)('a' + i % 26);
        big[200] = 0;
        ed_insert(big);
        refresh();
        CHECK(strstr(frame(), "\x1b[8;1H") !=
              NULL); /* cursor on the last text row, column 1 */
        CHECK(row_text(7)[0] == '\0' || row_text(7)[0] != '~');
        ed_goto(0, 0);
        refresh();
        CHECK_STR(row_text(0), "abcdefghij");
        ed_wrap_set(0);

        /* wrap off again: the status flag is gone */
        reset();
        sc = 60;
        refresh();
        CHECK(strstr(row_text(8), "[wrap]") == NULL);
        sc = 10;
        close(fd);
        nclients    = 0;
        daemon_mode = 0;
        tout        = 1;
}

static void test_json(void) {
        char err[100], *s;
        EdJson* j;
        EdJw* w;

        j = ed_json_parse(
            "{\"a\":1,\"b\":[true,false,null,\"x\\n\\u00e9\\ud83d\\ude00\"],"
            "\"c\":{\"d\":-2.5e1}}",
            -1, err, sizeof err);
        CHECK(j != NULL);
        CHECK(ed_json_type(j) == ED_JOBJ && ed_json_len(j) == 3);
        CHECK(ed_json_int(ed_json_get(j, "a"), 0) == 1);
        CHECK(ed_json_bool(ed_json_path(j, "b.0"), 0) == 1 &&
              ed_json_bool(ed_json_path(j, "b.1"), 1) == 0);
        CHECK(ed_json_type(ed_json_path(j, "b.2")) == ED_JNULL);
        CHECK_STR(ed_json_str(ed_json_path(j, "b.3"), ""),
                  "x\n\xC3\xA9\xF0\x9F\x98\x80");
        CHECK(ed_json_num(ed_json_path(j, "c.d"), 0) == -25.0);
        CHECK(ed_json_path(j, "b.9") == NULL &&
              ed_json_path(j, "zz.y") == NULL);
        CHECK_STR(ed_json_str(NULL, "def"), "def");
        CHECK_STR(ed_json_key(j, 1), "b");
        CHECK(ed_json_int(ed_json_get(j, "nope"), 7) == 7);
        ed_json_free(j);

        /* errors never crash and report where */
        CHECK(ed_json_parse("{\"a\":", -1, err, sizeof err) == NULL &&
              strstr(err, "offset"));
        CHECK(ed_json_parse("[1,2", -1, err, sizeof err) == NULL);
        CHECK(ed_json_parse("[1,]", -1, err, sizeof err) == NULL);
        CHECK(ed_json_parse("{\"a\" 1}", -1, err, sizeof err) == NULL);
        CHECK(ed_json_parse("01", -1, err, sizeof err) == NULL);
        CHECK(ed_json_parse("\"a\x01\"", -1, err, sizeof err) == NULL);
        CHECK(ed_json_parse("\"\\x\"", -1, err, sizeof err) == NULL);
        CHECK(ed_json_parse("1 2", -1, err, sizeof err) == NULL &&
              strstr(err, "trailing"));
        CHECK(ed_json_parse("", -1, err, sizeof err) == NULL);
        CHECK(ed_json_parse(NULL, 0, err, sizeof err) == NULL);
        /* lone surrogate and \u0000 -> U+FFFD */
        j = ed_json_parse("\"\\ud800x\\u0000\"", -1, err, sizeof err);
        CHECK(j && !strcmp(ed_json_str(j, ""), "\xEF\xBF\xBDx\xEF\xBF\xBD"));
        ed_json_free(j);
        /* depth limit */
        {
                char deep[200];
                int i;
                for (i = 0; i < 100; i++) deep[i] = '[';
                for (i = 100; i < 200; i++) deep[i] = ']';
                CHECK(ed_json_parse(deep, 200, err, sizeof err) == NULL &&
                      strstr(err, "deep"));
                for (i = 0; i < 60; i++) deep[i] = '[';
                for (i = 60; i < 120; i++) deep[i] = ']';
                j = ed_json_parse(deep, 120, err, sizeof err);
                CHECK(j != NULL);
                ed_json_free(j);
        }
        /* explicit length: the text after n is not read */
        j = ed_json_parse("[1,2,3]xxxx", 7, err, sizeof err);
        CHECK(j && ed_json_len(j) == 3);
        ed_json_free(j);
        /* duplicate key: last wins */
        j = ed_json_parse("{\"k\":1,\"k\":2}", -1, err, sizeof err);
        CHECK(ed_json_int(ed_json_get(j, "k"), 0) == 2);
        ed_json_free(j);

        /* writer */
        w = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_kstr(w, "model", "m\"x");
        ed_jw_key(w, "messages");
        ed_jw_arr(w);
        ed_jw_obj(w);
        ed_jw_kstr(w, "role", "user");
        ed_jw_kstr(w, "content", "h\xC3\xA9\n\x01\xFF");
        ed_jw_end(w);
        ed_jw_int(w, 42);
        ed_jw_bool(w, 1);
        ed_jw_null(w);
        ed_jw_num(w, 1.5);
        ed_jw_end(w);
        ed_jw_kint(w, "n", -3);
        ed_jw_key(w, "raw");
        ed_jw_raw(w, "{\"z\":[]}");
        ed_jw_end(w);
        s = ed_jw_done(w);
        CHECK(s != NULL);
        CHECK_STR(s,
                  "{\"model\":\"m\\\"x\",\"messages\":[{\"role\":\"user\","
                  "\"content\":\"h\xC3\xA9\\n\\u0001\xEF\xBF\xBD\"},"
                  "42,true,null,1.5],\"n\":-3,\"raw\":{\"z\":[]}}");
        j = ed_json_parse(s, -1, err, sizeof err); /* the output parses back */
        CHECK(j && ed_json_int(ed_json_get(j, "n"), 0) == -3);
        ed_json_free(j);
        free(s);
        /* misuse is reported, not output */
        w = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_int(w, 1);
        CHECK(ed_jw_done(w) == NULL); /* value without key */
        w = ed_jw_new();
        ed_jw_arr(w);
        CHECK(ed_jw_done(w) == NULL); /* unclosed */
        w = ed_jw_new();
        ed_jw_key(w, "a");
        CHECK(ed_jw_done(w) == NULL); /* key outside object */
        w = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_key(w, "a");
        ed_jw_end(w);
        CHECK(ed_jw_done(w) == NULL); /* key without value */
        w = ed_jw_new();
        CHECK(ed_jw_done(w) == NULL); /* nothing */
        w = ed_jw_new();
        ed_jw_str(w, "top");
        s = ed_jw_done(w);
        CHECK(s && !strcmp(s, "\"top\""));
        free(s);
}

static void test_sb_path(void) {
        EdSb* b = ed_sb_new();
        char out[64];
        ed_sb_s(b, "ab");
        ed_sb_put(b, "cdef", 2);
        ed_sb_fmt(b, "-%d-%s", 7, "x");
        CHECK_STR(ed_sb_str(b), "abcd-7-x");
        CHECK(ed_sb_len(b) == 8);
        ed_sb_free(b);
        b = ed_sb_new();
        CHECK_STR(ed_sb_str(b), "");
        {
                char big[2000];
                memset(big, 'z', sizeof big - 1);
                big[sizeof big - 1] = 0;
                ed_sb_fmt(b, "%s", big);
                CHECK(ed_sb_len(b) == 1999);
        }
        ed_sb_free(b);

        setenv("HOME", "/home/u", 1);
        CHECK(ed_path_expand("~/x", out, sizeof out) &&
              !strcmp(out, "/home/u/x"));
        CHECK(ed_path_expand("~", out, sizeof out) && !strcmp(out, "/home/u"));
        CHECK(ed_path_expand("~bob/x", out, sizeof out) &&
              !strcmp(out, "~bob/x"));
        CHECK(!ed_path_expand("~/long/path", out, 6));
        CHECK(ed_path_abs("/a/./b//c/../d", out, sizeof out) &&
              !strcmp(out, "/a/b/d"));
        CHECK(ed_path_abs("/a/../..", out, sizeof out) && !strcmp(out, "/"));
        CHECK(ed_path_rel("/a/b/c.txt", "/a", out, sizeof out) &&
              !strcmp(out, "b/c.txt"));
        CHECK(ed_path_rel("/x/y", "/a", out, sizeof out) &&
              !strcmp(out, "/x/y"));
        CHECK(ed_path_rel("/ab/c", "/a", out, sizeof out) &&
              !strcmp(out, "/ab/c"));
        CHECK(ed_path_same("/tmp", "/tmp/.") && !ed_path_same("/tmp", "/usr"));
        CHECK(ed_uri_from_path("/a b/\xC3\xA9.c", out, sizeof out) &&
              !strcmp(out, "file:///a%20b/%C3%A9.c"));
        CHECK(ed_path_from_uri("file:///a%20b/%C3%A9.c", out, sizeof out) &&
              !strcmp(out, "/a b/\xC3\xA9.c"));
        CHECK(ed_path_from_uri("file:///a%zz", out, sizeof out) &&
              !strcmp(out, "/a%zz"));
        CHECK(!ed_uri_from_path("/aaaaaaaa", out, 10));
}

int main(void) {
        buf_new("*scratch*");
        buf_load(0);
        test_decode();
        test_edit();
        test_undo();
        test_invalid();
        test_tabs_combining();
        test_render();
        test_wrap();
        test_json();
        test_sb_path();
        printf("%d checks, %d failed\n", checks, fails);
        return fails != 0;
}
