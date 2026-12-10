#include "core.h"

void ed_prefix(int key, int base) {
        int i;
        VEC_FIND(i, nprefixes, prefixes[i].key == key);
        if (i == nprefixes)
                VEC_ADD(prefixes, nprefixes, capprefixes)->key = key;
        prefixes[i].base = base;
}
