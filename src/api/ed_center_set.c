#include "core.h"

void ed_center_set(int on)
{
    centermode = on != 0;
    if (!centermode && roff < 0) roff = 0;
    need_redraw = 1;
}
