#include "core.h"

void ed_bind(int key, void (*fn)(void)) {
        int i;
        VEC_FIND(i, nbinds, binds[i].key == key);
        if (i == nbinds) VEC_ADD(binds, nbinds, capbinds)->key = key;
        binds[i].fn    = fn;
        binds[i].owner = cur_owner;
}
