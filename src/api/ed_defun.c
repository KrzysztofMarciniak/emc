#include "core.h"

void ed_defun(const char *name, void (*fn)(void))
{
    int i;
    for (i = 0; i < ncmds; i++)
        if (!strcmp(cmds[i].name, name)) { cmds[i].fn = fn; return; }
    if (ncmds < MAXCMD) {
        strncpy(cmds[ncmds].name, name, sizeof cmds[0].name - 1);
        cmds[ncmds].fn = fn;
        ncmds++;
    }
}
