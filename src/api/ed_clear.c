#include "core.h"

void ed_clear(void) {
        char* t;
        if (CB->nrows > 1 || CB->rows[0].n) {
                t = ed_text();
                undo_rec(0, 0, 0, t,
                         (int)strlen(t) - 1); /* ed_text adds a final \n */
                free(t);
        }
        while (CB->nrows > 0) row_free(CB->nrows - 1);
        row_insert(0, "", 0);
        CB->cx = CB->cy = roff = coff = 0;
        CB->dirty                     = 0;
        CB->modcount++;
        need_redraw = 1;
}
