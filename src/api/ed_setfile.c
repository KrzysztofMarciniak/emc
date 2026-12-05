#include "core.h"

void ed_setfile(const char *f) { strncpy(fname, f, sizeof fname - 1); fname[sizeof fname - 1] = 0; }
