#include "core.h"

int ed_buf_kill(const char* name) {
        int i = buf_find(name), t, j;
        Buffer* b;
        if (i < 0 || nbufs < 2) return 0;
        j = side_win();
        if (j >= 0 && wins[j].buf == i) ed_side_close();
        if (i == curbuf) {
                t = (prevbuf >= 0 && prevbuf != i) ? prevbuf : (i == 0 ? 1 : 0);
                buf_save();
                buf_load(t);
        }
        b = bufs[i];
        recover_forget(b);
        for (j = 0; j < b->nrows; j++) free(b->rows[j].s);
        free(b->rows);
        undo_free(b);
        free(b);
        memmove(&bufs[i], &bufs[i + 1],
                sizeof(Buffer*) * (size_t)(nbufs - i - 1));
        nbufs--;
        if (curbuf > i) curbuf--;
        for (j = 0, t = 0; j < nspans; j++) {
                if (spans[j].buf == i) continue;
                spans[t] = spans[j];
                if (spans[t].buf > i) spans[t].buf--;
                t++;
        }
        nspans = t;
        for (j = 0, t = 0; j < nvirts; j++) {
                if (virts[j].buf == i) {
                        free(virts[j].text);
                        continue;
                }
                virts[t] = virts[j];
                if (virts[t].buf > i) virts[t].buf--;
                t++;
        }
        nvirts = t;
        for (j = 0; j < MAXWIN; j++) {
                if (!wins[j].used) continue;
                if (wins[j].buf == i) {
                        wins[j].buf = curbuf;
                        wins[j].cx = wins[j].cy = wins[j].roff = wins[j].coff =
                            0;
                } else if (wins[j].buf > i)
                        wins[j].buf--;
        }
        if (prevbuf == i)
                prevbuf = -1;
        else if (prevbuf > i)
                prevbuf--;
        if (markbuf == i)
                mky = -1;
        else if (markbuf > i)
                markbuf--;
        return 1;
}
