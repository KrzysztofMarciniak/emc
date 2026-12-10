#include "../json.h"

void ed_jw_arr(EdJw* w) {
        if (!w) return;
        json_value(w);
        if (w->err) return;
        if (w->depth >= JMAXDEPTH) {
                w->err = 1;
                return;
        }
        bc(&w->b, '[');
        w->ctx[w->depth]   = 'a';
        w->cnt[w->depth++] = 0;
}
