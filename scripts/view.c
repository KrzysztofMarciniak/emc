/* view.c - zoom the current window, center mode.  C-x z  C-x c */
#include "emc.h"

static void zoom(void) { ed_zoom_set(!ed_zoom_get()); }

static void center(void)
{
    ed_center_set(!ed_center_get());
    ed_msg(ed_center_get() ? "center mode on" : "center mode off");
}

void init(void)
{
    ed_bind(CX('z'), zoom);
    ed_bind(CX('c'), center);
    ed_defun("zoom-window", zoom);
    ed_defun("center-mode", center);
}
