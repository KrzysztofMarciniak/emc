#include "../json.h"

void ed_jw_int(EdJw* w, long n) {
        char t[32];
        if (!w) return;
        json_value(w);
        if (w->err) return;
        sprintf(t, "%ld", n);
        bs(&w->b, t);
}
