#include "core.h"

int ed_mark_y(void) {
        return (mky >= 0 && markbuf == curbuf && mky < CB->nrows) ? mky : -1;
}
