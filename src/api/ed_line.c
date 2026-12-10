#include "core.h"

const char* ed_line(int y) {
        return (y >= 0 && y < CB->nrows) ? CB->rows[y].s : "";
}
