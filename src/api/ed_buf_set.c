#include "core.h"

/* replace the whole content of a buffer (created if missing) */
void ed_buf_set(const char *name, const char *text)
{
    int i = buf_new(name), c = curbuf, w;
    if (i < 0) return;
    win_init();
    buf_save();
    buf_load(i);
    undo_off++;
    ed_clear();
    ed_insert(text);
    undo_off--;
    undo_reset();
    cx = cy = roff = coff = 0;
    dirty = 0;
    buf_save();
    buf_load(c);
    for (w = 0; w < MAXWIN; w++)
        if (wins[w].used && w != curwin && wins[w].buf == i)
            wins[w].cx = wins[w].cy = wins[w].roff = wins[w].coff = 0;
    need_redraw = 1;
}
