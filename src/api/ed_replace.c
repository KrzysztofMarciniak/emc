#include "core.h"

/* replace [y0,x0)..[y1,x1) with s; cursor ends after the inserted text */
void ed_replace(int y0, int x0, int y1, int x1, const char* s) {
        int n, y;
        order_pos(&y0, &x0, &y1, &x1);
        if (y0 == y1)
                n = x1 - x0;
        else {
                n = CB->rows[y0].n - x0 + 1 + x1;
                for (y = y0 + 1; y < y1; y++) n += CB->rows[y].n + 1;
        }
        CB->cy = y0;
        CB->cx = x0;
        while (n-- > 0) del_char();
        ed_insert(s);
}
