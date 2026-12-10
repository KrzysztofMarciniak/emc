#include "core.h"

/* "~" and "~/x" -> $HOME and $HOME/x; anything else is copied. 1 on success, 0
 * if out is too small */
int ed_path_expand(const char* in, char* out, int n) {
        const char* h;
        int r;
        if (in[0] == '~' && (in[1] == '/' || !in[1]) &&
            (h = getenv("HOME")) != NULL)
                r = snprintf(out, (size_t)n, "%s%s", h, in + 1);
        else
                r = snprintf(out, (size_t)n, "%s", in);
        return r >= 0 && r < n;
}
