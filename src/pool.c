/* pool.c - a small pool of worker threads behind ed_thread / ed_job and the
 * autosave. jobs are queued (bounded); a worker runs work() and hands the job
 * back; the editor thread runs done() from its poll loop, in submission
 * order, so done() may call any ed_* function. workers never touch editor
 * state and never receive signals. */
#include <pthread.h>
#include <signal.h>

#include "core.h"

#define NWORKERS 4
#define QMAX 64

typedef struct Job Job;

struct Job {
        void (*work)(void*);
        void (*done)(void*);
        void (*done2)(void*, int);
        void* arg;
        int buf_id, owner;
        Job* next;
};

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv  = PTHREAD_COND_INITIALIZER;
static Job *qhead, *qtail, *finished;
static int qlen, nworkers, idle_workers, pfd[2] = {-1, -1};

static void* worker(void* unused) {
        sigset_t all;
        Job* j;
        char c = 1;

        (void)unused;
        sigfillset(&all);
        pthread_sigmask(SIG_BLOCK, &all,
                        NULL); /* signals belong to the editor thread */
        for (;;) {
                pthread_mutex_lock(&mu);
                while (!qhead) {
                        idle_workers++;
                        pthread_cond_wait(&cv, &mu);
                        idle_workers--;
                }
                j     = qhead;
                qhead = j->next;
                if (!qhead) qtail = NULL;
                qlen--;
                pthread_mutex_unlock(&mu);

                j->work(j->arg);

                pthread_mutex_lock(&mu);
                j->next  = finished;
                finished = j;
                pthread_mutex_unlock(&mu);
                if (write(pfd[1], &c, 1) <
                    0) { /* pipe full: the reader is already woken */
                }
        }
        return NULL;
}

/* editor thread: run the done callbacks of finished jobs, oldest first */
static void reap(int fd) {
        char b[64];
        Job *l, *j, *n, *fifo = NULL;

        while (read(fd, b, sizeof b) > 0);
        pthread_mutex_lock(&mu);
        l        = finished;
        finished = NULL;
        pthread_mutex_unlock(&mu);
        for (j = l; j; j = n) {
                n       = j->next;
                j->next = fifo;
                fifo    = j;
        }
        for (j = fifo; j; j = n) {
                n = j->next;
                if (j->done)
                        guard_p(j->owner, j->done, j->arg);
                else if (j->done2)
                        guard_pi(j->owner, j->done2, j->arg,
                                 j->buf_id == 0 || buf_by_id(j->buf_id) >= 0);
                free(j);
        }
}

static int start_worker(void) {
        pthread_t t;
        pthread_attr_t a;
        int ok;
        pthread_attr_init(&a);
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        ok = pthread_create(&t, &a, worker, NULL) == 0;
        pthread_attr_destroy(&a);
        return ok;
}

/* 1 if queued. 0 if the queue is full or no thread could be started: the
 * caller must handle that (work is never run on the editor thread). */
int pool_submit(void (*work)(void*), void* arg, void (*done)(void*),
                void (*done2)(void*, int), int buf_id) {
        Job* j;

        if (!work) return 0;
        if (pfd[0] < 0) {
                if (pipe(pfd) < 0) {
                        pfd[0] = pfd[1] = -1;
                        return 0;
                }
                fcntl(pfd[0], F_SETFL, O_NONBLOCK);
                fcntl(pfd[1], F_SETFL, O_NONBLOCK);
                fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
                fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
                watch_add_core(pfd[0], reap);
        }
        j         = (Job*)xrealloc(NULL, sizeof *j);
        j->work   = work;
        j->done   = done;
        j->done2  = done2;
        j->arg    = arg;
        j->buf_id = buf_id;
        j->owner  = cur_owner;
        j->next   = NULL;
        pthread_mutex_lock(&mu);
        if (qlen >= QMAX) {
                pthread_mutex_unlock(&mu);
                free(j);
                return 0;
        }
        if (idle_workers <= qlen &&
            nworkers < NWORKERS) { /* nobody free to take it: one more worker */
                if (start_worker())
                        nworkers++;
                else if (nworkers == 0) {
                        pthread_mutex_unlock(&mu);
                        free(j);
                        return 0;
                }
        }
        if (qtail)
                qtail->next = j;
        else
                qhead = j;
        qtail = j;
        qlen++;
        pthread_cond_signal(&cv);
        pthread_mutex_unlock(&mu);
        return 1;
}
