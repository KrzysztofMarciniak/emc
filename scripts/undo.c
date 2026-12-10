/* undo.c - undo / redo. one command = one step; typing is grouped (20 chars).
 */
#include "emc.h"

static void undo(void) { ed_undo(); }

static void redo(void) { ed_redo(); }

void init(void) {
        ed_bind(C('_'), undo); /* C-/ and C-_ both arrive as 31 */
        ed_bind(CX('u'), undo);
        ed_bind(M('_'), redo);
        ed_bind(CX(C('u')), redo);
        ed_defun("undo", undo);
        ed_defun("redo", redo);
}
