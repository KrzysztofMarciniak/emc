#include "core.h"

void ed_watch(int fd, void (*fn)(int))
{
    int i;
    for (i = 0; i < nwatch; i++)
        if (watches[i].fd == fd) { watches[i].fn = fn; return; }
    if (nwatch < 8) { watches[nwatch].fd = fd; watches[nwatch].fn = fn; nwatch++; }
}
