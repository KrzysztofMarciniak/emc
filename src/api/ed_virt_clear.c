#include "core.h"

void ed_virt_clear(int tag) {
        int i, t = 0;
        for (i = 0; i < nvirts; i++) {
                if (virts[i].buf == curbuf &&
                    (tag < 0 || virts[i].tag == tag)) {
                        free(virts[i].text);
                        continue;
                }
                virts[t++] = virts[i];
        }
        nvirts      = t;
        need_redraw = 1;
}
