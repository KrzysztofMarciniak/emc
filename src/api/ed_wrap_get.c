#include "core.h"

int ed_wrap_get(void) { return curbuf >= 0 ? bufs[curbuf]->wrap : 0; }
