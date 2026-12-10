#include "core.h"

const char* ed_cmd_name(int i) {
        return (i >= 0 && i < ncmds) ? cmds[i].name : "";
}
