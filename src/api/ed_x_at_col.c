#include "core.h"

/* byte index of the character that covers display column col (line length past
 * the end) */
int ed_x_at_col(int y, int col) {
        int j = 0, c = 0, w, l, cp;
        if (y < 0 || y >= CB->nrows) return 0;
        while (j < CB->rows[y].n) {
                w = u8_cellw(CB->rows[y].s, CB->rows[y].n, j, c, &l, &cp);
                if (col < c + w) break;
                c += w;
                j += l;
        }
        return j;
}
