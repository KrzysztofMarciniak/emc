/* recover.c - get back text that was only in memory when emc died.
 * the core autosaves modified buffers to ed_state_dir() and dumps them there
 * on a crash (<dir>/p<pid>-b<n>.rec). at startup this script looks for files of
 * sessions that no longer run and says so; M-x recover-files opens each one in
 * a buffer "<name>~recovered" (file name set, buffer marked modified) and
 * removes the recovery file. M-x recover-discard deletes them instead. */
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emc.h"

/* "p123-b4.rec" -> 123, or 0 */
static int owner_pid(const char* n) {
        int pid;
        char tail[16];
        if (sscanf(n, "p%d-b%15s", &pid, tail) != 2) return 0;
        return strstr(n, ".rec") ? pid : 0;
}

static int dead(int pid) {
        return pid > 0 && kill(pid, 0) != 0 && errno == ESRCH;
}

static int count_files(void) {
        const char* dir = ed_state_dir();
        struct dirent* e;
        DIR* d;
        int n = 0;
        if (!*dir || !(d = opendir(dir))) return 0;
        while ((e = readdir(d)))
                if (dead(owner_pid(e->d_name))) n++;
        closedir(d);
        return n;
}

/* parse "emc-recover 1\nname: N\nfile: F\n\nTEXT" */
static int restore(const char* path) {
        char* s = NULL;
        char name[64], file[256], buf[300];
        char *p, *e;
        long n;
        FILE* fp = fopen(path, "rb");

        if (!fp) return 0;
        fseek(fp, 0, SEEK_END);
        n = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (n < 0 || !(s = (char*)malloc((size_t)n + 1))) {
                fclose(fp);
                return 0;
        }
        if (fread(s, 1, (size_t)n, fp) != (size_t)n) {
                fclose(fp);
                free(s);
                return 0;
        }
        fclose(fp);
        s[n] = 0;
        if (strncmp(s, "emc-recover 1\nname: ", 20) != 0) {
                free(s);
                return 0;
        }
        p = s + 20;
        e = strchr(p, '\n');
        if (!e) {
                free(s);
                return 0;
        }
        *e = 0;
        snprintf(name, sizeof name, "%.50s", p);
        p = e + 1;
        if (strncmp(p, "file: ", 6) != 0) {
                free(s);
                return 0;
        }
        p += 6;
        e = strchr(p, '\n');
        if (!e) {
                free(s);
                return 0;
        }
        *e = 0;
        snprintf(file, sizeof file, "%s", p);
        p = e + 1;
        if (*p == '\n') p++;
        snprintf(buf, sizeof buf, "%.50s~recovered", name);
        ed_buf_switch(buf);
        ed_buf_set(buf, p);
        if (file[0]) ed_setfile(file);
        ed_set_modified(1);
        free(s);
        return 1;
}

static void each(int remove_only) {
        const char* dir = ed_state_dir();
        struct dirent* e;
        DIR* d;
        char path[600];
        int n = 0;

        if (!*dir || !(d = opendir(dir))) {
                ed_msg("no recovery directory");
                return;
        }
        while ((e = readdir(d))) {
                if (!dead(owner_pid(e->d_name))) continue;
                snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
                if (remove_only || restore(path)) {
                        if (remove(path) == 0) n++;
                }
        }
        closedir(d);
        snprintf(path, sizeof path, "%d recovery file(s) %s", n,
                 remove_only ? "removed" : "restored");
        ed_msg(path);
}

static void recover_files(void) { each(0); }

static void recover_discard(void) { each(1); }

void init(void) {
        char m[120];
        int n = count_files();
        ed_defun("recover-files", recover_files);
        ed_defun("recover-discard", recover_discard);
        if (n > 0) {
                snprintf(m, sizeof m,
                         "%d unsaved buffer(s) from a crashed session: M-x "
                         "recover-files",
                         n);
                ed_msg(m);
        }
}
