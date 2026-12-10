#include "../json.h"

/* key of the next member; only inside an object */
void ed_jw_key(EdJw* w, const char* k) {
        if (!w || w->err) return;
        if (w->depth == 0 || w->ctx[w->depth - 1] != 'o' || w->key) {
                w->err = 1;
                return;
        }
        if (w->cnt[w->depth - 1]) bc(&w->b, ',');
        json_quote(&w->b, k ? k : "");
        bc(&w->b, ':');
        w->key = 1;
}
