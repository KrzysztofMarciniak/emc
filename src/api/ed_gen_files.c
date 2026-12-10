#include "core.h"

void ed_gen_files(const char* text, void (*add)(const char*)) {
        char dir[512], real[1024], path[2048], out[1100];
        const char *sl = strrchr(text, '/'), *base;
        size_t dl      = sl ? (size_t)(sl - text) + 1 : 0, bl;
        DIR* d;
        struct dirent* e;
        struct stat st;

        if (!strcmp(text, "~")) {
                add("~/");
                return;
        }
        if (dl >= sizeof dir) return;
        base = text + dl;
        bl   = strlen(base);
        memcpy(dir, text, dl);
        dir[dl] = 0;
        if (dl) {
                if (!ed_path_expand(dir, real, (int)sizeof real)) return;
        } else
                strcpy(real, ".");
        d = opendir(real);
        if (!d) return;
        while ((e = readdir(d)) != NULL) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                        continue;
                if (e->d_name[0] == '.' && base[0] != '.') continue;
                if (strncmp(e->d_name, base, bl)) continue;
                snprintf(path, sizeof path, "%s/%s", real, e->d_name);
                snprintf(
                    out, sizeof out, "%s%s%s", dir, e->d_name,
                    (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) ? "/" : "");
                add(out);
        }
        closedir(d);
}
