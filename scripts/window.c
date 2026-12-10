/* window.c - split the screen. C-x 2 stacks, C-x 3 goes side by side. */
#include "emc.h"

static void split_below(void) { ed_split(0); }

static void split_right(void) { ed_split(1); }

static void other(void) { ed_win_next(); }

static void close_win(void) { ed_win_close(); }

static void only(void) { ed_win_only(); }

void init(void) {
        ed_bind(CX('2'), split_below);
        ed_bind(CX('3'), split_right);
        ed_bind(CX('o'), other);
        ed_bind(CX('0'), close_win);
        ed_bind(CX('1'), only);
        ed_defun("split-window-below", split_below);
        ed_defun("split-window-right", split_right);
        ed_defun("other-window", other);
        ed_defun("delete-window", close_win);
        ed_defun("delete-other-windows", only);
}
