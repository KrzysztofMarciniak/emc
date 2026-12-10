#include "../json.h"

void ed_jw_null(EdJw* w) {
        if (!w) return;
        json_value(w);
        if (!w->err) bs(&w->b, "null");
}
