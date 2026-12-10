/* edit.c - basic editing */
#include <stdio.h>
#include <string.h>

#include "emc.h"

static void del(void) { ed_delete_chars(1); }

static void nl(void) {
        const char *f = ed_file(), *l = ed_line(ed_y());
        char p[1024];
        int n = (int)strlen(f);

        if (n && f[n - 1] == '/') { /* directory buffer: open this entry */
                if (l[0]) {
                        snprintf(p, sizeof p, "%s%s", f, l);
                        ed_find_file(p);
                }
                return;
        }
        ed_insert("\n");
}

static void tab(void) { ed_insert("\t"); }

static void backspace(void) {
        int x = ed_x(), y = ed_y();
        if (x > 0)
                ed_goto(y, ed_char_prev(y, x));
        else if (y > 0)
                ed_goto(y - 1, (int)strlen(ed_line(y - 1)));
        else
                return;
        ed_delete_chars(1);
}

void init(void) {
        ed_bind(C('d'), del);
        ed_bind(127, backspace);
        ed_bind(C('h'), backspace);
        ed_bind(C('m'), nl);
        ed_bind(C('j'), nl);
        ed_bind(C('i'), tab);
        ed_defun("delete-char", del);
        ed_defun("delete-backward-char", backspace);
        ed_defun("newline", nl);
        ed_defun("insert-tab", tab);
}
