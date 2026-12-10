#include "core.h"

const char* ed_buf_prev(void) {
        return prevbuf >= 0 ? bufs[prevbuf]->name : "";
}
