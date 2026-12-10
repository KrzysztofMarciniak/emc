/* files.c - directory listing and file identity helpers. */
#include "core.h"

int same_file(const char* a, const char* b) {
        char ra[4096], rb[4096];
        if (!strcmp(a, b)) return 1;
        return realpath(a, ra) && realpath(b, rb) && !strcmp(ra, rb);
}

static int cmp_name(const void* a, const void* b) {
        return strcmp(*(char* const*)a, *(char* const*)b);
}

/* fill the current buffer with the names in dir (dir ends with '/');
 * sub-directories get a trailing '/'. sorted, ".." included. */
void dir_fill(const char* dir) {
        DIR* d = opendir(dir);
        struct dirent* e;
        struct stat st;
        char path[4200], **v = NULL;
        int n = 0, i, l;

        if (!d) {
                setmsg("cannot read directory");
                return;
        }
        while ((e = readdir(d)) != NULL) {
                if (!strcmp(e->d_name, ".")) continue;
                snprintf(path, sizeof path, "%s%s", dir, e->d_name);
                l    = (int)strlen(e->d_name);
                v    = (char**)xrealloc(v, sizeof(char*) * (size_t)(n + 1));
                v[n] = sdup(e->d_name, l + 1);
                if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
                        v[n][l]     = '/';
                        v[n][l + 1] = 0;
                }
                n++;
        }
        closedir(d);
        qsort(v, (size_t)n, sizeof(char*), cmp_name);
        undo_off++;
        ed_clear();
        for (i = 0; i < n; i++) {
                if (i) ed_insert("\n");
                ed_insert(v[i]);
                free(v[i]);
        }
        free(v);
        undo_off--;
        undo_reset();
        ed_goto(0, 0);
        CB->dirty = 0;
}
