#include "core.h"

/* path relative to base (NULL: the current directory) when it lies inside it,
 * else path itself */
int ed_path_rel(const char* path, const char* base, char* out, int n) {
        char cwd[MAXPATH];
        size_t l;
        if (!base) {
                if (!getcwd(cwd, sizeof cwd)) cwd[0] = 0;
                base = cwd;
        }
        l = strlen(base);
        while (l > 1 && base[l - 1] == '/') l--;
        if (l && !strncmp(path, base, l) && (path[l] == '/' || l == 1) &&
            path[l + (l > 1)])
                return snprintf(out, (size_t)n, "%s", path + l + (l > 1)) < n;
        return snprintf(out, (size_t)n, "%s", path) < n;
}
