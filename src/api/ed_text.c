#include "core.h"

char *ed_text(void)
{
    Buf b;
    int y;
    b.b = NULL; b.n = 0; b.cap = 0;
    for (y = 0; y < nrows; y++) {
        bput(&b, rows[y].s, rows[y].n);
        bc(&b, '\n');
    }
    bc(&b, 0);
    return b.b;
}
