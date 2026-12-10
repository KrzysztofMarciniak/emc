#include "core.h"

void ed_float_close(int id) {
        int i;
        for (i = 0; i < MAXFLOAT; i++)
                if (floats[i].used && floats[i].id == id) {
                        floats[i].used = 0;
                        need_redraw    = 1;
                }
}
