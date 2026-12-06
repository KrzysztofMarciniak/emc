#include "core.h"

void ed_set_modified(int m) { dirty = m; undo_saved(!m); }
