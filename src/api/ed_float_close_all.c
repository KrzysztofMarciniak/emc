#include "core.h"

void ed_float_close_all(void) {
        int i;
        for (i = 0; i < MAXFLOAT; i++) floats[i].used = 0;
        need_redraw = 1;
}
