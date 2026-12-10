/* complete.c - TAB completion engine for prompts. */
#include "core.h"

static void cand_add(const char* c) {
        size_t n = strlen(ctext);
        int i;
        if (ncand >= MAXCAND || strncmp(c, ctext, n)) return;
        for (i = 0; i < ncand; i++)
                if (!strcmp(cand[i], c)) return;
        strncpy(cand[ncand], c, sizeof cand[0] - 1);
        cand[ncand][sizeof cand[0] - 1] = 0;
        ncand++;
}

/* TAB: extend buf to the longest common prefix, list matches in the modeline */
void complete(char* buf, int size,
              void (*gen)(const char*, void (*)(const char*))) {
        char text[512];
        const char* sl;
        int i, j, l, off, len;

        strncpy(text, buf, sizeof text - 1);
        text[sizeof text - 1] = 0;
        ctext                 = text;
        ncand                 = 0;
        hint[0]               = 0;
        guard_gen(cur_owner, gen, text, cand_add);
        if (!ncand) {
                snprintf(hint, sizeof hint, "[no match]");
                return;
        }
        l = (int)strlen(cand[0]);
        for (i = 1; i < ncand; i++) {
                for (j = 0; j < l && cand[i][j] == cand[0][j]; j++);
                l = j;
        }
        if (l >= size) l = size - 1;
        l = u8_snap(cand[0], (int)strlen(cand[0]), l);
        if (l > (int)strlen(buf)) {
                memcpy(buf, cand[0], (size_t)l);
                buf[l] = 0;
        }
        if (ncand == 1) {
                snprintf(hint, sizeof hint, "[sole completion]");
                return;
        }
        sl  = strrchr(text, '/');
        off = sl ? (int)(sl - text) + 1 : 0;
        len = snprintf(hint, sizeof hint, "%d matches:", ncand);
        for (i = 0; i < ncand; i++) {
                int k = (int)strlen(cand[i] + off) + 2;
                if (len + k + 4 >= (int)sizeof hint) {
                        snprintf(hint + len, sizeof hint - (size_t)len, " ...");
                        break;
                }
                len += snprintf(hint + len, sizeof hint - (size_t)len, " %s",
                                cand[i] + off);
        }
}
