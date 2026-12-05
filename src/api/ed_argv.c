#include "core.h"

const char *ed_argv(int i) { return (i >= 0 && i < targc) ? targv[i] : ""; }
