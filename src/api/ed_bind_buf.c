#include "core.h"

/* buffer-local key binding: only active while that buffer is current */
void ed_bind_buf(const char *buf, int key, void (*fn)(void))
{
    int i;
    for (i = 0; i < nbb; i++)
        if (bbinds[i].key == key && !strcmp(bbinds[i].buf, buf)) { bbinds[i].fn = fn; return; }
    if (nbb >= MAXBB) return;
    strncpy(bbinds[nbb].buf, buf, sizeof bbinds[0].buf - 1);
    bbinds[nbb].key = key;
    bbinds[nbb].fn = fn;
    nbb++;
}
