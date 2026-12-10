#include "core.h"

int ed_win_count(void) {
        win_init();
        return nwins;
}
