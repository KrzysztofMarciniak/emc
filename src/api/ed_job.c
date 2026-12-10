#include "core.h"

/* like ed_thread, for work that belongs to a buffer (see ed_buf_id): when the
 * work is finished, done(arg, ok) runs on the editor thread with ok = 0 if
 * that buffer was killed in the meantime (so a stale result is dropped).
 * buf_id 0 = no buffer. returns 1 if queued. */
int ed_job(int buf_id, void (*work)(void*), void* arg,
           void (*done)(void*, int ok)) {
        return pool_submit(work, arg, NULL, done, buf_id);
}
