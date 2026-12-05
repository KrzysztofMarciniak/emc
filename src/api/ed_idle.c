#include "core.h"

void ed_idle(void (*fn)(void))
{
    int i;
    for (i = 0; i < nidle; i++)
        if (idles[i] == fn) return;
    if (nidle < 8) idles[nidle++] = fn;
}
