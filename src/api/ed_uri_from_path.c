#include "core.h"

/* file:// URI of an absolute path (everything but letters, digits and "/._~-"
 * is %XX escaped). 1 on success, 0 if out is too small */
int ed_uri_from_path(const char* path, char* out, int n) {
        int o = 7;
        unsigned char c;
        if (n < 8) return 0;
        memcpy(out, "file://", 7);
        for (; *path; path++) {
                c = (unsigned char)*path;
                if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                    (c >= 'A' && c <= 'Z') || (c && strchr("/._~-", c))) {
                        if (o + 1 >= n) return 0;
                        out[o++] = (char)c;
                } else {
                        if (o + 3 >= n) return 0;
                        sprintf(out + o, "%%%02X", c);
                        o += 3;
                }
        }
        out[o] = 0;
        return 1;
}
