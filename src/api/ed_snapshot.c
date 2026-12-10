#include "core.h"

/* a copy of the buffer's text (lines joined with '\n', no trailing newline) and
 * the modcount it was taken at. a worker may read it freely. NULL if there is
 * no such buffer. free with ed_snap_free. */
EdSnap* ed_snapshot(const char* name) {
        int i = buf_find(name), j;
        Buffer* b;
        EdSnap* s;
        Buf t;

        if (i < 0) return NULL;
        b     = bufs[i];
        t.b   = NULL;
        t.n   = 0;
        t.cap = 0;
        for (j = 0; j < b->nrows; j++) {
                bput(&t, b->rows[j].s, b->rows[j].n);
                if (j < b->nrows - 1) bc(&t, '\n');
        }
        bc(&t, 0);
        t.n--;
        s           = (EdSnap*)xrealloc(NULL, sizeof *s);
        s->text     = t.b;
        s->n        = t.n;
        s->modcount = b->modcount;
        s->buf_id   = b->id;
        return s;
}
