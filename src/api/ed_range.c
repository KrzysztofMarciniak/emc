#include "core.h"

char* ed_range(int y0, int x0, int y1, int x1) {
        Buf b;
        int y, s0, e0;
        order_pos(&y0, &x0, &y1, &x1);
        b.b   = NULL;
        b.n   = 0;
        b.cap = 0;
        for (y = y0; y <= y1; y++) {
                s0 = (y == y0) ? x0 : 0;
                e0 = (y == y1) ? x1 : CB->rows[y].n;
                if (e0 > s0) bput(&b, CB->rows[y].s + s0, e0 - s0);
                if (y < y1) bc(&b, '\n');
        }
        bc(&b, 0);
        return b.b;
}
