#include "core.h"

/* a number that names the buffer for as long as it lives and is never given to
 * another buffer. 0 if there is no such buffer. */
int ed_buf_id(const char* name) {
        int i = buf_find(name);
        return i < 0 ? 0 : bufs[i]->id;
}
