#include "core.h"

/* append text to the end of any buffer (created if missing) without
 * switching to it. views whose cursor sat at the end follow the output. */
void ed_buf_append(const char *name, const char *text)
{
    int i = buf_new(name), c = curbuf, w, follow, od;
    if (i < 0) return;
    win_init();
    buf_save();
    buf_load(i);
    od = dirty;
    follow = (cy == nrows - 1 && cx == rows[cy].n);
    {
        int oy = cy, ox = cx;
        for (w = 0; w < MAXWIN; w++)
            if (wins[w].used && w != curwin && wins[w].buf == i &&
                wins[w].cy >= nrows - 1)
                wins[w].cy = 1 << 30;     /* snap to end below */
        cy = nrows - 1;
        cx = rows[cy].n;
        undo_off++;
        ed_insert(text);
        undo_off--;
        undo_reset();
        if (!follow) { cy = oy; cx = ox; }
    }
    dirty = od;
    for (w = 0; w < MAXWIN; w++)
        if (wins[w].used && w != curwin && wins[w].buf == i && wins[w].cy == (1 << 30)) {
            wins[w].cy = nrows - 1;
            wins[w].cx = rows[nrows - 1].n;
        }
    buf_save();
    buf_load(c);
    need_redraw = 1;
}
