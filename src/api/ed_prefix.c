#include "core.h"

void ed_prefix(int key, int base)
{
    int i;
    for (i = 0; i < nprefixes; i++)
        if (prefixes[i].key == key) { prefixes[i].base = base; return; }
    if (nprefixes < (int)(sizeof prefixes / sizeof prefixes[0])) {
        prefixes[nprefixes].key = key;
        prefixes[nprefixes].base = base;
        nprefixes++;
    }
}
