#include "core.h"

/* absolute path of f: "~" expanded, symlinks resolved when it exists, else the
 * current directory is prepended and "." / ".." / "//" are removed in the text.
 * 1 on success, 0 if out is too small */
int ed_path_abs(const char* f, char* out, int n) {
        char t[MAXPATH], r[MAXPATH], cwd[MAXPATH], *seg, *save, *o;
        int len;

        if (!ed_path_expand(f, t, (int)sizeof t)) return 0;
        if (realpath(t, r)) return snprintf(out, (size_t)n, "%s", r) < n;
        if (t[0] == '/')
                snprintf(r, sizeof r, "%s", t);
        else {
                if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "/");
                if (snprintf(r, sizeof r, "%s/%s", cwd, t) >= (int)sizeof r)
                        return 0;
        }
        o = out;
        if (n < 2) return 0;
        *o  = 0;
        len = 0;
        for (seg = strtok_r(r, "/", &save); seg;
             seg = strtok_r(NULL, "/", &save)) {
                if (!strcmp(seg, ".")) continue;
                if (!strcmp(seg, "..")) {
                        while (len > 0 && out[len - 1] != '/') len--;
                        if (len > 0) len--;
                        out[len] = 0;
                        continue;
                }
                if (len + 1 + (int)strlen(seg) >= n) return 0;
                out[len++] = '/';
                strcpy(out + len, seg);
                len += (int)strlen(seg);
        }
        if (len == 0) {
                out[0] = '/';
                out[1] = 0;
        }
        return 1;
}
