#include "core.h"

int ed_redo(void) { return undo_run(1); }
