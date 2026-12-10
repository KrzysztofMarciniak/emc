#include "core.h"

/* code point of the character at byte x; -1 for an invalid byte, 0 at the end
 * of the line */
int ed_char_at(int y, int x) {
        int cp;
        if (y < 0 || y >= CB->nrows || x < 0 || x >= CB->rows[y].n) return 0;
        u8_dec(CB->rows[y].s + x, CB->rows[y].s + CB->rows[y].n, &cp);
        return cp;
}
