#include "../json.h"

/* a string; invalid UTF-8 becomes U+FFFD, control characters are escaped */
void ed_jw_str(EdJw* w, const char* s) {
        if (!w) return;
        json_value(w);
        if (!w->err) json_quote(&w->b, s ? s : "");
}
