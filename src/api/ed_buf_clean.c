#include "core.h"

/* mark the buffer unmodified, but only if it still has the modcount a snapshot
 * was taken at (nothing was typed while it was being saved). 1 if cleaned. */
int ed_buf_clean(const char* name, int modcount) {
        int i = buf_find(name);
        if (i < 0 || bufs[i]->modcount != modcount) return 0;
        bufs[i]->dirty = 0;
        need_redraw    = 1;
        return 1;
}
