#include "../json.h"

void ed_jw_bool(EdJw* w, int b) {
        if (!w) return;
        json_value(w);
        if (!w->err) bs(&w->b, b ? "true" : "false");
}
