#include "core.h"

void ed_set_modified(int m) {
        CB->dirty = m;
        undo_saved(!m);
}
