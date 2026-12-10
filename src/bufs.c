/* bufs.c - buffer table. CB is the current buffer. */
#include "core.h"

/* the text, cursor, modified flag and file name live in the Buffer itself;
 * only the window's scroll position moves with a switch */
void buf_save(void) {
        if (curbuf < 0) return;
        CB->roff = roff;
        CB->coff = coff;
}

void buf_load(int i) {
        curbuf = i;
        roff   = CB->roff;
        coff   = CB->coff;
}

/* run on buffer i without switching windows or touching the scroll position:
 *   int old = buf_push(i);  ...edit...  buf_pop(old); */
int buf_push(int i) {
        int old = curbuf;
        curbuf  = i;
        return old;
}

void buf_pop(int old) { curbuf = old; }

int buf_find(const char* name) {
        int i;
        for (i = 0; i < nbufs; i++)
                if (!strncmp(bufs[i]->name, name, sizeof bufs[i]->name - 1))
                        return i;
        return -1;
}

static int last_buf_id;

int buf_by_id(int id) {
        int i;
        for (i = 0; i < nbufs; i++)
                if (bufs[i]->id == id) return i;
        return -1;
}

int buf_new(const char* name) {
        Buffer* b;
        int i = buf_find(name);
        if (i >= 0) return i;
        if (nbufs >= MAXBUF) return -1;
        b = (Buffer*)xrealloc(NULL, sizeof *b);
        memset(b, 0, sizeof *b);
        strncpy(b->name, name, sizeof b->name - 1);
        b->rows      = (Row*)xrealloc(NULL, sizeof(Row));
        b->rows[0].s = sdup("", 0);
        b->rows[0].n = 0;
        b->nrows     = 1;
        b->id        = ++last_buf_id;
        bufs[nbufs]  = b;
        return nbufs++;
}
