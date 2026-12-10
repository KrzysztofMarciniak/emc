#include "core.h"

/* 1 if a and b name the same file ("~" expanded, symlinks resolved) */
int ed_path_same(const char* a, const char* b) {
        char x[MAXPATH], y[MAXPATH];
        if (!ed_path_expand(a, x, (int)sizeof x) ||
            !ed_path_expand(b, y, (int)sizeof y))
                return 0;
        return same_file(x, y);
}
