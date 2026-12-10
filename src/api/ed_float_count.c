#include "core.h"

int ed_float_count(void) {
        int i, n = 0;
        for (i = 0; i < MAXFLOAT; i++)
                if (floats[i].used) n++;
        return n;
}
