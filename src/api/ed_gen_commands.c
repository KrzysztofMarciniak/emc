#include "core.h"

void ed_gen_commands(const char* text, void (*add)(const char*)) {
        int i;
        (void)text;
        for (i = 0; i < ncmds; i++) add(cmds[i].name);
}
