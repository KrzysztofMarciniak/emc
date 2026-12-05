/* bufs.c - buffer table. rows/cx/cy/... are the working state of the
 * current buffer; switching saves them into bufs[cur] and loads the target. */
#include "core.h"

void buf_save(void)
{
    Buffer *b;
    if (curbuf < 0) return;
    b = bufs[curbuf];
    b->rows = rows; b->nrows = nrows; b->cx = cx; b->cy = cy;
    b->roff = roff; b->coff = coff; b->dirty = dirty;
    b->modcount = modcount;
    strcpy(b->fname, fname);
}

void buf_load(int i)
{
    Buffer *b = bufs[i];
    rows = b->rows; nrows = b->nrows; cx = b->cx; cy = b->cy;
    roff = b->roff; coff = b->coff; dirty = b->dirty;
    modcount = b->modcount;
    strcpy(fname, b->fname);
    curbuf = i;
}

int buf_find(const char *name)
{
    int i;
    for (i = 0; i < nbufs; i++)
        if (!strncmp(bufs[i]->name, name, sizeof bufs[i]->name - 1)) return i;
    return -1;
}

int buf_new(const char *name)
{
    Buffer *b;
    int i = buf_find(name);
    if (i >= 0) return i;
    if (nbufs >= MAXBUF) return -1;
    b = (Buffer *)xrealloc(NULL, sizeof *b);
    memset(b, 0, sizeof *b);
    strncpy(b->name, name, sizeof b->name - 1);
    b->rows = (Row *)xrealloc(NULL, sizeof(Row));
    b->rows[0].s = sdup("", 0);
    b->rows[0].n = 0;
    b->nrows = 1;
    bufs[nbufs] = b;
    return nbufs++;
}
