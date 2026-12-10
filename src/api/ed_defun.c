#include "core.h"

void ed_defun(const char* name, void (*fn)(void)) {
        int i;
        Cmd* c;
        VEC_FIND(i, ncmds, !strcmp(cmds[i].name, name));
        if (i == ncmds) {
                c = VEC_ADD(cmds, ncmds, capcmds);
                memset(c, 0, sizeof *c);
                strncpy(c->name, name, sizeof c->name - 1);
        }
        cmds[i].fn    = fn;
        cmds[i].owner = cur_owner;
}
