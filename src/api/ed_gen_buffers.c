#include "core.h"

/* completion generators: they call add() for every possible full string;
 * the core keeps those that start with the typed text. */
void ed_gen_buffers(const char* text, void (*add)(const char*)) {
        int i;
        (void)text;
        for (i = 0; i < nbufs; i++) add(bufs[i]->name);
}
