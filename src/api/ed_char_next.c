#include "core.h"

/* byte index of the next character boundary after x (the line length at the
 * end) */
int ed_char_next(int y, int x) {
        int s;
        if (y < 0 || y >= CB->nrows) return 0;
        if (x < 0) x = 0;
        if (x >= CB->rows[y].n) return CB->rows[y].n;
        s = u8_snap(CB->rows[y].s, CB->rows[y].n, x);
        return s + u8_clen(CB->rows[y].s + s, CB->rows[y].n - s);
}
