/* search.c - forward regex search, C-s again with empty input repeats */
#include "emc.h"
#include <regex.h>
#include <string.h>
#include <stdlib.h>

static char last[128];

static void search(void)
{
    regex_t rx;
    regmatch_t m;
    int i, n = ed_lines(), y, off, r;
    const char *l;

    if (!ed_prompt("search: ", last, sizeof last)) return;
    if (!last[0] || n <= 0) return;

    r = regcomp(&rx, last, REG_EXTENDED);
    if (r) {
        size_t len = regerror(r, &rx, NULL, 0);
        char *err = malloc(len);
        if (err) {
            regerror(r, &rx, err, len);
            ed_msg(err);
            free(err);
        } else {
            ed_msg("invalid regex");
        }
        return;
    }

    for (i = 0; i < n; i++) {
        y = (ed_y() + i) % n;
        off = i ? 0 : ed_x() + 1;
        l = ed_line(y);

        if (off > (int)strlen(l)) continue;

        if (regexec(&rx, l + off, 1, &m, off ? REG_NOTBOL : 0) == 0) {
            ed_goto(y, off + (int)m.rm_so);
            regfree(&rx);
            return;
        }
    }

    regfree(&rx);
    ed_msg("not found");
}

void init(void)
{
    ed_bind(C('s'), search);
    ed_defun("search-forward", search);
}
