#include "../json.h"

/* the finished JSON as a malloc'd string, and frees the writer. NULL if it
 * was used wrongly (value without key, unclosed container, nothing written) */
char* ed_jw_done(EdJw* w) {
        char* r = NULL;
        if (!w) return NULL;
        if (!w->err && w->depth == 0 && w->b.n) {
                bc(&w->b, 0);
                r = w->b.b;
        } else
                free(w->b.b);
        free(w);
        return r;
}
