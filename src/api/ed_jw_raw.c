#include "../json.h"

/* insert text that is already valid JSON as one value (the caller guarantees
 * it) */
void ed_jw_raw(EdJw* w, const char* json) {
        if (!w || !json) return;
        json_value(w);
        if (!w->err) bs(&w->b, json);
}
