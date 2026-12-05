#include "core.h"

void ed_hl_add(int tag, int y, int x0, int x1, const char *sgr)
{
    Span *p;
    if (x1 <= x0 || nspans >= MAXSPAN) return;
    if (nspans == capspans) {
        capspans = capspans ? capspans * 2 : 64;
        spans = (Span *)xrealloc(spans, sizeof(Span) * (size_t)capspans);
    }
    p = &spans[nspans++];
    p->buf = curbuf; p->tag = tag; p->y = y; p->x0 = x0; p->x1 = x1;
    strncpy(p->sgr, sgr ? sgr : "7", sizeof p->sgr - 1);
    p->sgr[sizeof p->sgr - 1] = 0;
    need_redraw = 1;
}
