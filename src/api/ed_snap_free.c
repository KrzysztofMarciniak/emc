#include "core.h"

void ed_snap_free(EdSnap* s) {
        if (!s) return;
        free(s->text);
        free(s);
}
