#include "core.h"

void ed_watch(int fd, void (*fn)(int)) {
        int i;
        VEC_FIND(i, nwatch, watches[i].fd == fd);
        if (i == nwatch) VEC_ADD(watches, nwatch, capwatch)->fd = fd;
        watches[i].fn    = fn;
        watches[i].owner = cur_owner;
}
