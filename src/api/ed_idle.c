#include "core.h"

void ed_idle(void (*fn)(void)) {
        int i;
        VEC_FIND(i, nidle, idles[i].fn == fn);
        if (i == nidle) VEC_ADD(idles, nidle, capidle)->fn = fn;
        idles[i].owner = cur_owner;
}
