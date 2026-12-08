#include "core.h"

/* edit counter of the current buffer: bumps on every edit, and each
 * buffer keeps its own, so edits elsewhere never change it. */
int ed_modcount(void) { return CB->modcount; }
