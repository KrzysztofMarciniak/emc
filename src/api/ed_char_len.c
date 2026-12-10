#include "core.h"

/* bytes of the character at byte x of line y: 0 at the end of the line or
 * outside the buffer, 1 for an invalid byte */
int ed_char_len(int y, int x) {
        if (y < 0 || y >= CB->nrows || x < 0 || x >= CB->rows[y].n) return 0;
        return u8_clen(CB->rows[y].s + x, CB->rows[y].n - x);
}
