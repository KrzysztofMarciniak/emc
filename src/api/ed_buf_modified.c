#include "core.h"

int ed_buf_modified(int i)
{
    if (i < 0 || i >= nbufs) return 0;
    return i == curbuf ? dirty : bufs[i]->dirty;
}
