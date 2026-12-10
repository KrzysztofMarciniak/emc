#include "core.h"

/* a floating window showing buffer buf at screen cell (y, x), h rows by w
 * columns including the border; h or w 0: fit the text. see emc.h. */
int ed_float_open(const char* buf, int y, int x, int h, int w, int flags) {
        return float_open(buf, y, x, h, w, flags);
}
