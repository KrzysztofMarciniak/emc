#include "core.h"

/* byte index of the character boundary before x (0 at the start of the line) */
int ed_char_prev(int y, int x) {
        int s;
        if (y < 0 || y >= CB->nrows || x <= 0) return 0;
        if (x > CB->rows[y].n) x = CB->rows[y].n;
        s = u8_snap(CB->rows[y].s, CB->rows[y].n, x);
        return s < x ? s : u8_prev(CB->rows[y].s, x);
}
