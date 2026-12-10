#include "../json.h"

/* close the innermost object or array */
void ed_jw_end(EdJw* w) {
        if (!w || w->err) return;
        if (w->depth == 0 || w->key) {
                w->err = 1;
                return;
        }
        bc(&w->b, w->ctx[--w->depth] == 'o' ? '}' : ']');
}
