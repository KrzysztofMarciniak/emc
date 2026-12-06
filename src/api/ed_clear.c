#include "core.h"

void ed_clear(void)
{
    char *t;
    if (nrows > 1 || rows[0].n) {
        t = ed_text();
        undo_rec(0, 0, 0, t, (int)strlen(t) - 1);   /* ed_text adds a final \n */
        free(t);
    }
    while (nrows > 0) row_free(nrows - 1);
    row_insert(0, "", 0);
    cx = cy = roff = coff = 0;
    dirty = 0;
    modcount++;
    need_redraw = 1;
}
