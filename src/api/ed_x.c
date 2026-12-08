#include "core.h"

/* script API, exported to JIT code */
int ed_x(void) { return CB->cx; }
