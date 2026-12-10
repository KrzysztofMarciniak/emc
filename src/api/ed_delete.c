#include "core.h"

/* delete n bytes; the end is rounded up so a character is never cut in two */
void ed_delete(int n) {
        int d;
        while (n > 0 && (d = del_cp()) > 0) n -= d;
}
