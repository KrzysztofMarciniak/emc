#include "core.h"

const char *ed_buf_cur(void) { return bufs[curbuf]->name; }
