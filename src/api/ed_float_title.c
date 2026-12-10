#include "core.h"

void ed_float_title(int id, const char* title) {
        int i;
        for (i = 0; i < MAXFLOAT; i++)
                if (floats[i].used && floats[i].id == id) {
                        snprintf(floats[i].title, sizeof floats[i].title, "%s",
                                 title ? title : "");
                        need_redraw = 1;
                }
}
