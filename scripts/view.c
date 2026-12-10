/* view.c - zoom the current window, center-cursor, center-text, wrap.
 *   C-x z  zoom      C-x c  center-cursor      C-x t  center-text      C-x w
 * wrap */
#include <stdlib.h>

#include "emc.h"

#define TEXT_WIDTH 80

static void zoom(void) { ed_zoom_set(!ed_zoom_get()); }

static void center_cursor(void) {
        ed_center_cursor_set(!ed_center_cursor_get());
        ed_msg(ed_center_cursor_get() ? "center-cursor on"
                                      : "center-cursor off");
}

/* toggles for the current buffer only */
static void center_text(void) {
        ed_center_text_set(ed_center_text_get() ? 0 : TEXT_WIDTH);
        ed_msg(ed_center_text_get() ? "center-text on" : "center-text off");
}

/* long lines continue on the next row (current buffer only) */
static void wrap(void) {
        ed_wrap_set(!ed_wrap_get());
        ed_msg(ed_wrap_get() ? "wrap on" : "wrap off");
}

static void center_text_width(void) {
        char b[16];
        int w;
        if (!ed_prompt("text width (0 = off): ", b, sizeof b)) return;
        w = atoi(b);
        ed_center_text_set(w);
        ed_msg(w > 0 ? "center-text on" : "center-text off");
}

void init(void) {
        ed_bind(CX('z'), zoom);
        ed_bind(CX('c'), center_cursor);
        ed_bind(CX('t'), center_text);
        ed_bind(CX('w'), wrap);
        ed_defun("zoom-window", zoom);
        ed_defun("center-cursor", center_cursor);
        ed_defun("center-text", center_text);
        ed_defun("center-text-on-current-buffer", center_text);
        ed_defun("center-text-width", center_text_width);
        ed_defun("toggle-wrap", wrap);
        ed_defun("wrap-lines", wrap);
}
