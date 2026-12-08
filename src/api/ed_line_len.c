#include "core.h"

int ed_line_len(int y) { return (y >= 0 && y < CB->nrows) ? CB->rows[y].n : 0; }
