#include "core.h"

int ed_call(const char* name) {
        int i;
        for (i = 0; i < ncmds; i++)
                if (!strcmp(cmds[i].name, name)) {
                        guard_v(cmds[i].owner, cmds[i].fn);
                        return 1;
                }
        return 0;
}
