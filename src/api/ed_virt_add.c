#include "core.h"

/* virtual text: shown in front of byte column x of line y in the current
 * buffer, never part of it (cursor and edits ignore it). */
void ed_virt_add(int tag, int y, int x, const char* text, const char* sgr) {
        Virt* p;
        if (!text || !text[0] || y < 0 || x < 0 || nvirts >= MAXVIRT) return;
        if (y < CB->nrows) x = u8_snap(CB->rows[y].s, CB->rows[y].n, x);
        p       = VEC_ADD(virts, nvirts, capvirts);
        p->buf  = curbuf;
        p->tag  = tag;
        p->y    = y;
        p->x    = x;
        p->text = sdup(text, (int)strnlen(text, 64));
        strncpy(p->sgr, sgr ? sgr : "2;3", sizeof p->sgr - 1);
        p->sgr[sizeof p->sgr - 1] = 0;
        need_redraw               = 1;
}
