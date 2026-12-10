#include "core.h"

/* 1 if the buffer's file was changed by someone else since it was read or
 * last saved (check before saving, and offer to reload or overwrite) */
int ed_buf_disk_changed(const char* name) {
        int i = buf_find(name);
        return i >= 0 && file_changed(bufs[i]);
}
