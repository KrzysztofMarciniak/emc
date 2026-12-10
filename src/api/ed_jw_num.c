#include "../json.h"

/* NaN and infinity are written as null */
void ed_jw_num(EdJw* w, double d) {
        char t[40];
        if (!w) return;
        json_value(w);
        if (w->err) return;
        if (d != d || d - d != 0) {
                bs(&w->b, "null");
                return;
        }
        sprintf(t, "%.17g", d);
        bs(&w->b, t);
}
