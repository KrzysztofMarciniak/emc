#include "core.h"

int ed_line_len(int y) { return (y >= 0 && y < nrows) ? rows[y].n : 0; }
