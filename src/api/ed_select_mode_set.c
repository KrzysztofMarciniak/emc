#include "core.h"

/* select mode for a buffer (by name, it need not exist yet): the whole
 * cursor line is highlighted, like an item in a menu */
void ed_select_mode_set(const char* buf, int on) {
        int i;
        if (!buf) return;
        for (i = 0; i < nsel; i++)
                if (!strncmp(selnames[i], buf, sizeof selnames[0] - 1)) break;
        if (on && i == nsel && nsel < MAXSEL) {
                strncpy(selnames[nsel], buf, sizeof selnames[0] - 1);
                selnames[nsel][sizeof selnames[0] - 1] = 0;
                nsel++;
        } else if (!on && i < nsel) {
                memmove(selnames[i], selnames[i + 1],
                        sizeof selnames[0] * (size_t)(nsel - i - 1));
                nsel--;
        }
        need_redraw = 1;
}
