#include "core.h"

int ed_select_mode_get(const char* buf) {
        int i;
        if (!buf) return 0;
        for (i = 0; i < nsel; i++)
                if (!strncmp(selnames[i], buf, sizeof selnames[0] - 1))
                        return 1;
        return 0;
}
