/* script_test.c - runs the real scripts (movement, edit, kill, info) against
 * the core with key presses, no terminal and no libtcc:  make test */
#include "../src/core.h"

void movement_init(void);
void edit_init(void);
void kill_init(void);
void info_init(void);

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

/* what main.c does for one key */
static void press(int k) {
        int i;
        for (i = 0; i < nbinds; i++)
                if (binds[i].key == k) break;
        undo_begin(i == nbinds && IS_SELFINS(k));
        if (i < nbinds)
                binds[i].fn();
        else if (IS_SELFINS(k)) {
                if (k < 128)
                        insert_char(k);
                else
                        insert_cp(k - U(0));
        }
        prevkey = k;
}

static void type(const char* s) /* typed text: ASCII and U(cp) keys */
{
        int cp, l;
        while (*s) {
                l = ed_utf8_decode(s, &cp);
                press(cp < 128 ? cp : U(cp));
                s += l;
        }
}

static void reset(const char* text) {
        ed_clear();
        undo_reset();
        ed_mark_clear();
        ed_goto(0, 0);
        prevkey = 0;
        if (text) ed_insert(text);
        ed_goto(0, 0);
}

static char* dump(void) {
        char* t          = ed_text();
        t[strlen(t) - 1] = 0;
        return t;
}

static void test_typing(void) {
        char* t;
        reset(NULL);
        type("h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC \xF0\x9F\x98\x80");
        t = dump();
        CHECK_STR(t, "h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC \xF0\x9F\x98\x80");
        free(t);
        /* one undo takes back a run of typed characters, whole characters only
         */
        CHECK(undo_run(0) == 1);
        t = dump();
        CHECK(u8_valid(t, -1));
        free(t);
        ed_bind(U(0x3bb), NULL); /* binding a character is accepted */
}

static void test_movement(void) {
        reset(
            "\xC3\xA9\xE6\x97\xA5x\n\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\nabcde"
            "f");
        press(C('f'));
        CHECK(ed_x() == 2);
        press(C('f'));
        CHECK(ed_x() == 5);
        press(C('f'));
        CHECK(ed_x() == 6);
        press(C('f'));
        CHECK(ed_y() == 1 && ed_x() == 0); /* over the line break */
        press(C('b'));
        CHECK(ed_y() == 0 && ed_x() == 6);
        press(C('b'));
        CHECK(ed_x() == 5);
        press(C('b'));
        CHECK(ed_x() == 2);
        press(C('b'));
        CHECK(ed_x() == 0);
        /* up/down keep the display column */
        reset(
            "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\nabcdef\n\xC3\xA9\xC3\xA9\xC3"
            "\xA9\xC3\xA9");
        ed_goto(0, 3); /* after the first wide char: column 2 */
        press(C('n'));
        CHECK(ed_y() == 1 && ed_x() == 2); /* column 2 on "abcdef" */
        press(C('n'));
        CHECK(ed_y() == 2 && ed_x() == 4); /* column 2 on e-acute x4: byte 4 */
        press(C('p'));
        CHECK(ed_y() == 1 && ed_x() == 2);
        press(C('p'));
        CHECK(ed_y() == 0 && ed_x() == 3);
        press(C('p'));
        CHECK(ed_y() == 0); /* top: stays */
        ed_goto(2, 8);
        prevkey = 0; /* a new vertical move */
        press(C('n'));
        CHECK(ed_y() == 2 && ed_x() == 8); /* bottom: column kept */
        /* words */
        reset("na\xC3\xAFve caf\xC3\xA9 x");
        press(M('f'));
        CHECK(ed_x() == 6); /* whole word with the accent */
        press(M('f'));
        CHECK(ed_x() == 12);
        press(M('b'));
        CHECK(ed_x() == 7);
        press(M('b'));
        CHECK(ed_x() == 0);
}

static void test_edit(void) {
        char* t;
        reset(
            "a\xE6\x97\xA5"
            "b\xF0\x9F\x98\x80"
            "c");
        ed_goto(0, 4);
        press(127); /* backspace over a 3-byte char */
        t = dump();
        CHECK_STR(t,
                  "ab\xF0\x9F\x98\x80"
                  "c");
        free(t);
        CHECK(ed_x() == 1);
        press(C('d'));
        t = dump();
        CHECK_STR(t,
                  "a\xF0\x9F\x98\x80"
                  "c");
        free(t);
        press(C('d')); /* the 4-byte emoji */
        t = dump();
        CHECK_STR(t, "ac");
        free(t);
        reset("\xC3\xA9\nz");
        ed_goto(1, 0);
        press(127); /* joins the lines */
        t = dump();
        CHECK_STR(t, "\xC3\xA9z");
        free(t);
        CHECK(ed_x() == 2);
}

static void test_mark_all(void) {
        char* t;
        reset("one\n\xE6\x97\xA5\xE6\x9C\xAC\nthree");
        ed_goto(1, 3);
        press(CX('h'));
        CHECK(ed_mark_y() == 2 && ed_mark_x() == 5); /* mark at the end */
        CHECK(ed_y() == 0 && ed_x() == 0);           /* cursor at the start */
        press(M('w'));                               /* copy everything */
        CHECK(ed_mark_y() < 0);
        ed_goto(2, 5);
        press(C('y'));
        t = dump();
        CHECK_STR(t,
                  "one\n\xE6\x97\xA5\xE6\x9C\xAC\nthreeone\n\xE6\x97\xA5\xE6"
                  "\x9C\xAC\nthree");
        free(t);
        /* cut everything */
        press(CX('h'));
        press(C('w'));
        t = dump();
        CHECK_STR(t, "");
        free(t);
        /* empty buffer: no crash */
        press(CX('h'));
        CHECK(ed_y() == 0 && ed_x() == 0);
        reset("only");
        press(CX('h'));
        press(M('w'));
        press(C('y'));
        t = dump();
        CHECK_STR(t, "onlyonly");
        free(t);
}

static void test_info(void) {
        char* t;
        reset("a\xC3\xA9\xE6\x97\xA5");
        ed_goto(0, 1);
        press(CX('='));
        CHECK(strstr(msg, "U+00E9") && strstr(msg, "2 bytes") &&
              strstr(msg, "col 2"));
        ed_goto(0, 3);
        press(CX('='));
        CHECK(strstr(msg, "U+65E5") && strstr(msg, "width 2"));
        ed_goto(0, 6);
        press(CX('='));
        CHECK(strstr(msg, "end of line"));
        reset("a\xFF");
        ed_goto(0, 1);
        press(CX('='));
        CHECK(strstr(msg, "invalid byte 0xFF"));

        /* json-format */
        reset(
            "{\"a\":[1,2,{\"b\":\"\xC3\xA9\\n\"}],\"c\":null,\"d\":{},\"e\":[],"
            "\"f\":-1.5,\"g\":true}");
        CHECK(ed_call("json-format"));
        t = dump();
        CHECK_STR(t,
                  "{\n  \"a\": [\n    1,\n    2,\n    {\n      \"b\": "
                  "\"\xC3\xA9\\n\"\n    }\n  ],\n"
                  "  \"c\": null,\n  \"d\": {},\n  \"e\": [],\n  \"f\": "
                  "-1.5,\n  \"g\": true\n}");
        free(t);
        CHECK_STR(msg, "json formatted");
        ed_call("json-format"); /* formatting twice is stable */
        t = dump();
        CHECK(strstr(t, "\"g\": true\n}") != NULL);
        free(t);
        /* a syntax error puts the cursor on it and changes nothing */
        reset("{\"a\": 1,\n \"b\": ]}");
        ed_call("json-format");
        CHECK(strstr(msg, "offset") != NULL);
        CHECK(ed_y() == 1);
        t = dump();
        CHECK_STR(t, "{\"a\": 1,\n \"b\": ]}");
        free(t);
        /* region only */
        reset("x = {\"k\":[1]};");
        ed_goto(0, 4);
        ed_mark_set();
        ed_goto(0, 13);
        ed_call("json-format");
        t = dump();
        CHECK_STR(t, "x = {\n  \"k\": [\n    1\n  ]\n};");
        free(t);
}

int main(void) {
        buf_new("*scratch*");
        buf_load(0);
        movement_init();
        edit_init();
        kill_init();
        info_init();
        test_typing();
        test_movement();
        test_edit();
        test_mark_all();
        test_info();
        printf("%d script checks, %d failed\n", checks, fails);
        return fails != 0;
}
