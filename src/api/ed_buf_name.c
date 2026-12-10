#include "core.h"

const char* ed_buf_name(int i) {
        return (i >= 0 && i < nbufs) ? bufs[i]->name : "";
}
