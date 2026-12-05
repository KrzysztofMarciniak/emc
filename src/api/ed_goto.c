#include "core.h"

void ed_goto(int y, int x)
{
    if (y < 0) y = 0;
    if (y >= nrows) y = nrows - 1;
    need_redraw = 1;
    cy = y;
    if (x < 0) x = 0;
    if (x > rows[cy].n) x = rows[cy].n;
    cx = x;
}
