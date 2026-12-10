#include "core.h"

static int hexv(int c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
}

/* path of a file:// URI (%XX decoded). 1 on success, 0 if out is too small */
int ed_path_from_uri(const char* u, char* out, int n) {
        int o = 0, h, l;
        if (!strncmp(u, "file://", 7)) u += 7;
        for (; *u; u++) {
                if (o + 1 >= n) return 0;
                if (*u == '%' && (h = hexv(u[1])) >= 0 &&
                    (l = hexv(u[2])) >= 0) {
                        out[o++] = (char)(h * 16 + l);
                        u += 2;
                } else
                        out[o++] = *u;
        }
        out[o] = 0;
        return 1;
}
