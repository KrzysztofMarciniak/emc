#include "core.h"

void ed_bind(int key, void (*fn)(void))
{
    int i;
    for (i = 0; i < nbinds; i++)
        if (binds[i].key == key) { binds[i].fn = fn; return; }
    if (nbinds < (int)(sizeof binds / sizeof binds[0])) {
        binds[nbinds].key = key;
        binds[nbinds].fn = fn;
        nbinds++;
    }
}
