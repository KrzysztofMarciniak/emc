#include "core.h"

/* display column of byte x (tabs, wide and combining characters; virtual text
 * not counted) */
int ed_col(int y, int x) {
        if (y < 0 || y >= CB->nrows) return 0;
        return u8_col(CB->rows[y].s, CB->rows[y].n, x < 0 ? 0 : x);
}
