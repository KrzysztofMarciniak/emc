#include "core.h"

/* append text to the end of any buffer (created if missing) without
 * switching to it. views whose cursor sat at the end follow the output. */
void ed_buf_append(const char* name, const char* text) {
        int i = buf_new(name), c = curbuf, w, follow, od;
        if (i < 0) return;
        win_init();
        c      = buf_push(i);
        od     = CB->dirty;
        follow = (CB->cy == CB->nrows - 1 && CB->cx == CB->rows[CB->cy].n);
        {
                int oy = CB->cy, ox = CB->cx;
                for (w = 0; w < MAXWIN; w++)
                        if (wins[w].used && w != curwin && wins[w].buf == i &&
                            wins[w].cy >= CB->nrows - 1)
                                wins[w].cy = 1 << 30; /* snap to end below */
                CB->cy = CB->nrows - 1;
                CB->cx = CB->rows[CB->cy].n;
                undo_off++;
                ed_insert(text);
                undo_off--;
                undo_reset();
                if (!follow) {
                        CB->cy = oy;
                        CB->cx = ox;
                }
        }
        CB->dirty = od;
        for (w = 0; w < MAXWIN; w++)
                if (wins[w].used && w != curwin && wins[w].buf == i &&
                    wins[w].cy == (1 << 30)) {
                        wins[w].cy = CB->nrows - 1;
                        wins[w].cx = CB->rows[CB->nrows - 1].n;
                }
        buf_pop(c);
        need_redraw = 1;
}
