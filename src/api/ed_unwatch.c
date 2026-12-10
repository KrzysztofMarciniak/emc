#include "core.h"

void ed_unwatch(int fd) {
        int i;
        for (i = 0; i < nwatch; i++)
                if (watches[i].fd == fd) {
                        memmove(&watches[i], &watches[i + 1],
                                sizeof(Watch) * (size_t)(nwatch - i - 1));
                        nwatch--;
                        return;
                }
}
