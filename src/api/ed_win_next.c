#include "core.h"

void ed_win_next(void) {
        int o[MAXWIN], c = 0, i;
        win_init();
        leaves(root, o, &c);
        for (i = 0; i < c && o[i] != curwin; i++);
        win_activate(o[(i + 1) % c]);
}
