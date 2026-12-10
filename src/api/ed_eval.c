#include "core.h"

int ed_eval(const char* code) {
        char* src;
        int r;
        src = (char*)xrealloc(NULL, strlen(code) + 64);
        sprintf(src, "void __ed_eval(void){ %s ; }\n", code);
        msg[0] = 0;
        r      = run_src(src, "__ed_eval", "eval");
        free(src);
        if (r && !msg[0]) setmsg("ok");
        return r;
}
