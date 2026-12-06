#include "core.h"
#include <pthread.h>

/* run work(arg) on its own thread; when it returns, done(arg) runs on the
 * editor thread (from the poll loop, like an ed_watch callback), so done()
 * may call any ed_* function. work() must NOT call any ed_* function or
 * touch editor state: it only computes / blocks and leaves its result in
 * arg. done may be NULL. returns 1 if the thread started. */

typedef struct Job Job;
struct Job { void (*work)(void *); void (*done)(void *); void *arg; Job *next; };

static Job *finished;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int pfd[2] = { -1, -1 };

static void *run(void *p)
{
    Job *j = (Job *)p;
    char c = 1;
    j->work(j->arg);
    pthread_mutex_lock(&mu);
    j->next = finished;
    finished = j;
    pthread_mutex_unlock(&mu);
    if (write(pfd[1], &c, 1) < 0) { /* pipe full: reader is already woken */ }
    return NULL;
}

static void reap(int fd)
{
    char b[64];
    Job *l, *j, *n, *fifo = NULL;
    while (read(fd, b, sizeof b) > 0)
        ;
    pthread_mutex_lock(&mu);
    l = finished;
    finished = NULL;
    pthread_mutex_unlock(&mu);
    for (j = l; j; j = n) { n = j->next; j->next = fifo; fifo = j; }   /* oldest first */
    for (j = fifo; j; j = n) {
        n = j->next;
        if (j->done) j->done(j->arg);
        free(j);
    }
}

int ed_thread(void (*work)(void *), void *arg, void (*done)(void *))
{
    pthread_t t;
    pthread_attr_t a;
    Job *j;
    int ok;

    if (!work) return 0;
    if (pfd[0] < 0) {
        if (pipe(pfd) < 0) { pfd[0] = pfd[1] = -1; return 0; }
        fcntl(pfd[0], F_SETFL, O_NONBLOCK);
        fcntl(pfd[1], F_SETFL, O_NONBLOCK);
        fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
        fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
        ed_watch(pfd[0], reap);
    }
    j = (Job *)xrealloc(NULL, sizeof *j);
    j->work = work; j->done = done; j->arg = arg; j->next = NULL;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    ok = pthread_create(&t, &a, run, j) == 0;
    pthread_attr_destroy(&a);
    if (!ok) free(j);
    return ok;
}
