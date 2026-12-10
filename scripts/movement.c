/* movement.c - cursor movement */
#include <string.h>

#include "emc.h"

static int goal; /* wanted display column for up/down */

static int len(int y) { return (int)strlen(ed_line(y)); }

static int at_start(void) { return ed_y() == 0 && ed_x() == 0; }

static int at_end(void) {
        return ed_y() == ed_lines() - 1 && ed_x() == len(ed_y());
}

static int w_after(void) { return ed_is_word(ed_char_at(ed_y(), ed_x())); }

static int w_before(void) {
        return ed_x() > 0 &&
               ed_is_word(ed_char_at(ed_y(), ed_char_prev(ed_y(), ed_x())));
}

static void left(void) {
        if (ed_x() > 0)
                ed_goto(ed_y(), ed_char_prev(ed_y(), ed_x()));
        else if (ed_y() > 0)
                ed_goto(ed_y() - 1, len(ed_y() - 1));
}

static void right(void) {
        if (ed_x() < len(ed_y()))
                ed_goto(ed_y(), ed_char_next(ed_y(), ed_x()));
        else if (ed_y() < ed_lines() - 1)
                ed_goto(ed_y() + 1, 0);
}

static void track_goal(void) {
        if (ed_prevkey() != C('n') && ed_prevkey() != C('p'))
                goal = ed_col(ed_y(), ed_x());
}

/* move n lines, keeping the display column */
static void vmove(int n) {
        int y = ed_y() + n;
        if (y < 0) y = 0;
        if (y > ed_lines() - 1) y = ed_lines() - 1;
        ed_goto(y, ed_x_at_col(y, goal));
}

static void down(void) {
        track_goal();
        vmove(1);
}

static void up(void) {
        track_goal();
        vmove(-1);
}

static void bol(void) { ed_goto(ed_y(), 0); }

static void eol(void) { ed_goto(ed_y(), len(ed_y())); }

static void top(void) { ed_goto(0, 0); }

static void bottom(void) { ed_goto(ed_lines() - 1, len(ed_lines() - 1)); }

static void pgdn(void) {
        track_goal();
        vmove(ed_rows() - 1);
}

static void pgup(void) {
        track_goal();
        vmove(-(ed_rows() - 1));
}

static void fword(void) {
        while (!at_end() && !w_after()) right();
        while (!at_end() && w_after()) right();
}

static void bword(void) {
        while (!at_start() && !w_before()) left();
        while (!at_start() && w_before()) left();
}

void init(void) {
        ed_bind(C('f'), right);
        ed_bind(C('b'), left);
        ed_bind(C('n'), down);
        ed_bind(C('p'), up);
        ed_bind(C('a'), bol);
        ed_bind(C('e'), eol);
        ed_bind(M('f'), fword);
        ed_bind(M('b'), bword);
        ed_bind(M('<'), top);
        ed_bind(M('>'), bottom);
        ed_bind(C('v'), pgdn);
        ed_bind(M('v'), pgup);
        ed_bind(C('l'), ed_recenter);
        ed_defun("forward-char", right);
        ed_defun("backward-char", left);
        ed_defun("next-line", down);
        ed_defun("previous-line", up);
        ed_defun("beginning-of-line", bol);
        ed_defun("end-of-line", eol);
        ed_defun("forward-word", fword);
        ed_defun("backward-word", bword);
        ed_defun("beginning-of-buffer", top);
        ed_defun("end-of-buffer", bottom);
        ed_defun("scroll-up", pgdn);
        ed_defun("scroll-down", pgup);
        ed_defun("recenter", ed_recenter);
}
