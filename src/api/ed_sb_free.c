#include "../json.h"

void ed_sb_free(EdSb* s) {
        if (!s) return;
        free(s->b.b);
        free(s);
}
