#include "core.h"

/* really exit (ed_quit only detaches in daemon mode) */
void ed_kill(void) { exit(0); }
