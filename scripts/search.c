/* search.c - forward search, C-s again with empty input repeats */
#include "emc.h"
#include <string.h>

static char last[128];

static void search(void)
{
    char q[128];
    int i, n = ed_lines(), y, off;
    const char *l, *p;

    if (!ed_prompt("search: ", q, sizeof q)) return;
    if (q[0]) strcpy(last, q);
    if (!last[0]) return;
    for (i = 0; i <= n; i++) {
        y = (ed_y() + i) % n;
        off = i ? 0 : ed_x() + 1;
        l = ed_line(y);
        if (off > (int)strlen(l)) continue;
        p = strstr(l + off, last);
        if (p) { ed_goto(y, (int)(p - l)); return; }
    }
    ed_msg("not found");
}

void init(void)
{
    ed_bind(C('s'), search);
    ed_defun("search-forward", search);
}
