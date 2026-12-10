#include <stdarg.h>

#include "../json.h"

/* printf into the builder */
void ed_sb_fmt(EdSb* s, const char* fmt, ...) {
        va_list ap;
        char t[512], *big;
        int n;

        if (!s) return;
        va_start(ap, fmt);
        n = vsnprintf(t, sizeof t, fmt, ap);
        va_end(ap);
        if (n < 0) return;
        if (n < (int)sizeof t) {
                ed_sb_put(s, t, n);
                return;
        }
        big = (char*)xrealloc(NULL, (size_t)n + 1);
        va_start(ap, fmt);
        vsnprintf(big, (size_t)n + 1, fmt, ap);
        va_end(ap);
        ed_sb_put(s, big, n);
        free(big);
}
