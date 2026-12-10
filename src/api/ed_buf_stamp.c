#include "core.h"

/* remember the buffer's file as it is on disk now (call after saving) */
void ed_buf_stamp(const char* name) {
        int i = buf_find(name);
        if (i >= 0) file_stamp(bufs[i]);
}
