#include "core.h"

/* buffer-local key binding: only active while that buffer is current */
void ed_bind_buf(const char* buf, int key, void (*fn)(void)) {
        int i;
        BBind* b;
        VEC_FIND(i, nbb, bbinds[i].key == key && !strcmp(bbinds[i].buf, buf));
        if (i == nbb) {
                b = VEC_ADD(bbinds, nbb, capbb);
                memset(b, 0, sizeof *b);
                strncpy(b->buf, buf, sizeof b->buf - 1);
                b->key = key;
        }
        bbinds[i].fn    = fn;
        bbinds[i].owner = cur_owner;
}
