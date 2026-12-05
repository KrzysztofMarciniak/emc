#include "core.h"

void ed_clear(void)
{
    while (nrows > 0) row_free(nrows - 1);
    row_insert(0, "", 0);
    cx = cy = roff = coff = 0;
    dirty = 0;
    modcount++;
    need_redraw = 1;
}
