#include "core.h"

int ed_buf_exists(const char *name) { return buf_find(name) >= 0; }
