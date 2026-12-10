#include "core.h"

/* run work(arg) on a worker thread; when it returns, done(arg) runs on the
 * editor thread (from the poll loop, like an ed_watch callback), so done()
 * may call any ed_* function. work() must NOT call any ed_* function or touch
 * editor state: it only computes / blocks and leaves its result in arg.
 * done may be NULL. jobs are queued on a pool of 4 workers (64 waiting at
 * most); done callbacks run in the order the jobs were started.
 * returns 1 if queued, 0 if the queue is full. */
int ed_thread(void (*work)(void*), void* arg, void (*done)(void*)) {
        return pool_submit(work, arg, done, NULL, 0);
}
