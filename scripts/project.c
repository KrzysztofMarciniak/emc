/* project.c - project mode: a root directory and a file tree beside the text.
 *
 *   C-x p p   open project (relative paths now start at its root)
 *   C-x p f   add a file, path relative to the root (directories are created)
 *   C-x p t   show / hide the tree
 *   C-x p s   move the tree to the other side
 *   C-x p k   close project
 *   in the tree:  RET open file / fold directory,  g refresh
 *
 * tree is on the left by default: in ~/.emc.c, inside init():
 *   ed_call("project-tree-right");       (or "project-tree-left") */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "emc.h"

#define TREE "*tree*"
#define WIDTH 30
#define MAXENT 2000
#define MAXOPEN 256

static char root[4096], before[4096];
static char* ent[MAXENT]; /* path of each tree line, relative; dirs end in / */
static int nent;
static char* opened[MAXOPEN]; /* unfolded directories */
static int nopen;
static int right_side, shown;
static char* last;
static time_t last_at;

static int find_open(const char* d) {
        int i;
        for (i = 0; i < nopen; i++)
                if (!strcmp(opened[i], d)) return i;
        return -1;
}

static int cmp(const void* a, const void* b) { /* directories first */
        const char *x = *(char* const*)a, *y = *(char* const*)b;
        int dx = x[strlen(x) - 1] == '/', dy = y[strlen(y) - 1] == '/';
        return dx != dy ? dy - dx : strcmp(x, y);
}

static void walk(const char* rel, int depth, EdSb* out) {
        char path[4096], **v = NULL;
        int n = 0, i, dir;
        DIR* d;
        struct dirent* e;
        struct stat st;

        snprintf(path, sizeof path, "%s/%s", root, rel);
        if (!(d = opendir(path))) return;
        while ((e = readdir(d)) != NULL) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") ||
                    !strcmp(e->d_name, ".git"))
                        continue;
                snprintf(path, sizeof path, "%s/%s%s", root, rel, e->d_name);
                dir = !lstat(path, &st) && S_ISDIR(st.st_mode);
                snprintf(path, sizeof path, "%s%s%s", rel, e->d_name,
                         dir ? "/" : "");
                v      = realloc(v, sizeof *v * (size_t)(n + 1));
                v[n++] = strdup(path);
        }
        closedir(d);
        if (n) qsort(v, (size_t)n, sizeof *v, cmp);
        for (i = 0; i < n; i++) {
                if (nent >= MAXENT) {
                        free(v[i]);
                        continue;
                }
                dir         = v[i][strlen(v[i]) - 1] == '/';
                ent[nent++] = v[i];
                ed_sb_fmt(out, "\n%*s%s%s", depth * 2, "",
                          !dir                   ? "  "
                          : find_open(v[i]) >= 0 ? "- "
                                                 : "+ ",
                          v[i] + strlen(rel));
                if (dir && find_open(v[i]) >= 0) walk(v[i], depth + 1, out);
        }
        free(v);
}

static void draw(int force) {
        EdSb* out;
        const char* base;
        int i;
        if (!shown || !root[0]) return;
        for (i = 0; i < nent; i++) free(ent[i]);
        nent = 0;
        out  = ed_sb_new();
        base = strrchr(root, '/');
        ed_sb_s(out, base && base[1] ? base + 1 : root);
        walk("", 0, out);
        if (force || !last || strcmp(last, ed_sb_str(out))) {
                free(last);
                last = strdup(ed_sb_str(out));
                ed_side_set(last);
        }
        ed_sb_free(out);
}

static void show(void) {
        if (!ed_side_open(TREE, right_side, WIDTH)) return;
        shown = 1;
        draw(1);
}

static void hide(void) {
        ed_side_close();
        shown = 0;
}

static void enter(void) {
        char p[8192];
        int i = ed_y() - 1, k;
        const char* e;
        if (i < 0 || i >= nent) return;
        e = ent[i];
        if (e[strlen(e) - 1] == '/') {
                if ((k = find_open(e)) >= 0) {
                        free(opened[k]);
                        opened[k] = opened[--nopen];
                } else if (nopen < MAXOPEN) {
                        opened[nopen++] = strdup(e);
                }
                draw(1);
                return;
        }
        snprintf(p, sizeof p, "%s/%s", root, e);
        ed_find_file(p); /* the core opens it outside the panel */
}

/* buffers opened with relative names must keep pointing at the same files
 * once the working directory changes */
static void absolutize(void) {
        char cur[256], name[256], abs[4096];
        int i;
        snprintf(cur, sizeof cur, "%s", ed_buf_cur());
        for (i = 0; i < ed_buf_count(); i++) {
                const char* f = ed_buf_file(i);
                if (!f[0] || f[0] == '/' || f[0] == '~') continue;
                if (!ed_path_abs(f, abs, sizeof abs)) continue;
                snprintf(name, sizeof name, "%s", ed_buf_name(i));
                ed_buf_switch(name);
                ed_setfile(abs);
        }
        ed_buf_switch(cur);
}

static void project_open(void) {
        char in[1024], full[4096], abs[4096], m[4200];
        struct stat st;
        if (!ed_prompt_c("project dir: ", in, sizeof in, ed_gen_files)) return;
        if (!ed_path_expand(in[0] ? in : ".", full, sizeof full) ||
            !realpath(full, abs) || stat(abs, &st) || !S_ISDIR(st.st_mode)) {
                ed_msg("not a directory");
                return;
        }
        absolutize();
        if (!root[0] && !getcwd(before, sizeof before)) before[0] = 0;
        if (chdir(abs)) {
                ed_msg("cannot enter directory");
                return;
        }
        snprintf(root, sizeof root, "%s", abs);
        setenv("EMC_PROJECT", root, 1); /* survives restart-config */
        while (nopen) free(opened[--nopen]);
        ed_call("lsp-reset"); /* language servers restart at the new root */
        ed_select_mode_set(TREE, 1);
        show();
        snprintf(m, sizeof m, "project: %s", root);
        ed_msg(m);
}

static void project_close(void) {
        if (!root[0]) return;
        hide();
        absolutize();
        if (before[0] && chdir(before)) ed_msg("cannot restore directory");
        root[0] = 0;
        unsetenv("EMC_PROJECT");
        ed_call("lsp-reset");
        ed_msg("project closed");
}

static void project_add(void) {
        char in[1024], p[8192], *s;
        if (!root[0]) {
                ed_msg("no project (C-x p p)");
                return;
        }
        if (!ed_prompt_c("new file (in project): ", in, sizeof in,
                         ed_gen_files) ||
            !in[0] || in[strlen(in) - 1] == '/')
                return;
        if (in[0] == '/' || in[0] == '~') {
                ed_msg("use a path relative to the project");
                return;
        }
        snprintf(p, sizeof p, "%s/%s", root, in);
        for (s = p + strlen(root) + 1; (s = strchr(s, '/')) != NULL; s++) {
                *s = 0;
                mkdir(p, 0777); /* may exist already */
                *s = '/';
        }
        if (access(p, F_OK)) { /* create it now so the tree shows it */
                FILE* f = fopen(p, "w");
                if (!f) {
                        ed_msg("cannot create file");
                        return;
                }
                fclose(f);
        }
        ed_find_file(p);
        draw(1);
}

static void toggle(void) {
        if (!root[0])
                ed_msg("no project (C-x p p)");
        else if (shown)
                hide();
        else
                show();
}

static void set_side(int r) {
        right_side = r;
        if (shown) show();
}

static void tree_left(void) { set_side(0); }

static void tree_right(void) { set_side(1); }

static void tree_swap(void) { set_side(!right_side); }

static void refresh_tree(void) { draw(1); }

static void idle(void) {
        time_t now = time(NULL);
        if (now - last_at < 2) return;
        last_at = now;
        draw(0);
}

void init(void) {
        const char* e = getenv("EMC_PROJECT");
        if (e) snprintf(root, sizeof root, "%s", e);
        ed_prefix(CX('p'), 4000);
        ed_bind(4000 + 'p', project_open);
        ed_bind(4000 + 'f', project_add);
        ed_bind(4000 + 't', toggle);
        ed_bind(4000 + 's', tree_swap);
        ed_bind(4000 + 'k', project_close);
        ed_bind_buf(TREE, C('m'), enter);
        ed_bind_buf(TREE, C('j'), enter);
        ed_bind_buf(TREE, 'g', refresh_tree);
        ed_select_mode_set(TREE, 1);
        ed_defun("project-open", project_open);
        ed_defun("project-add-file", project_add);
        ed_defun("project-close", project_close);
        ed_defun("project-tree-toggle", toggle);
        ed_defun("project-tree-left", tree_left);
        ed_defun("project-tree-right", tree_right);
        ed_idle(idle);
}
