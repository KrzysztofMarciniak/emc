/* ft.c - ft-mode: a tree of plain files is the outline.
 *
 *   root/math/index         body of "math"
 *   root/math/algebra       leaf node
 *   root/math/calculus/     node with children (own text in index)
 *
 * a node starts with "key: value" lines, a blank line, then the body:
 *
 *   title: Limits
 *   state: TODO
 *   tags: math calc
 *
 * root is $FT_ROOT (default ~/notes). state is free text, TODO / DONE are
 * the ones ft-todo cycles. everything is plain files: grep, mv, git work.
 *
 *   C-c o  ft-open      open the root directory
 *   C-c w  ft-new       create a node (math/algebra, or math/calculus/ for a
 *                       directory node) and open it
 *   C-c t  ft-todo      cycle state:  (none) -> TODO -> DONE -> (none)
 *   C-c a  ft-agenda    list nodes by state (default TODO), RET visits
 *   C-c m  ft-refile    move this node to another directory under root
 *   C-c x  ft-archive   move this node to root/.archive/, same relative path
 */
#include "emc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#define PATHSZ 1024
#define AGENDA "*ft-agenda*"

/* ---- paths ---- */

static void root_dir(char *out, int n)
{
    const char *r = getenv("FT_ROOT"), *h = getenv("HOME");
    if (r && *r) snprintf(out, n, "%s", r);
    else snprintf(out, n, "%s/notes", h ? h : ".");
    {   /* strip trailing slashes */
        int l = (int)strlen(out);
        while (l > 1 && out[l - 1] == '/') out[--l] = 0;
    }
}

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

/* mkdir -p */
static int mkdirs(const char *path)
{
    char t[PATHSZ];
    char *p;
    snprintf(t, sizeof t, "%s", path);
    for (p = t + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            if (mkdir(t, 0777) && errno != EEXIST) return 0;
            *p = '/';
        }
    }
    if (mkdir(t, 0777) && errno != EEXIST) return 0;
    return 1;
}

/* directory part of path: "a/b/c" -> "a/b" */
static void dir_of(const char *path, char *out, int n)
{
    const char *s = strrchr(path, '/');
    int l = s ? (int)(s - path) : 0;
    if (l >= n) l = n - 1;
    memcpy(out, path, (size_t)l);
    out[l] = 0;
}

static const char *base_of(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

/* current file as a real path that must live under root; rel gets the part
 * after root/. returns 1 on success. */
static int cur_rel(char *abs, int an, char *rel, int rn)
{
    char root[PATHSZ], rroot[PATH_MAX], rfile[PATH_MAX];
    int l;
    root_dir(root, sizeof root);
    if (!ed_file()[0] || !realpath(ed_file(), rfile)) {
        ed_msg("ft: buffer has no file on disk (save it first)");
        return 0;
    }
    if (!realpath(root, rroot)) {
        ed_msg("ft: root does not exist");
        return 0;
    }
    l = (int)strlen(rroot);
    if (strncmp(rfile, rroot, (size_t)l) || rfile[l] != '/') {
        ed_msg("ft: file is not under the ft root");
        return 0;
    }
    snprintf(abs, an, "%s", rfile);
    snprintf(rel, rn, "%s", rfile + l + 1);
    return 1;
}

/* ---- open / new ---- */

static void ft_open(void)
{
    char root[PATHSZ], p[PATHSZ + 2];
    root_dir(root, sizeof root);
    if (!is_dir(root) && !mkdirs(root)) { ed_msg("ft: cannot create root"); return; }
    snprintf(p, sizeof p, "%s/", root);
    ed_find_file(p);
}

static void ft_new(void)
{
    char in[PATHSZ], root[PATHSZ], path[2 * PATHSZ], dir[2 * PATHSZ];
    FILE *fp;
    int l;

    if (!ed_prompt("new node (a/b/name, a/b/ = directory node): ", in, sizeof in) || !in[0])
        return;
    root_dir(root, sizeof root);
    while (in[0] == '/') memmove(in, in + 1, strlen(in));
    if (strstr(in, "..")) { ed_msg("ft: '..' not allowed"); return; }
    l = (int)strlen(in);

    if (l && in[l - 1] == '/') {                    /* directory node */
        snprintf(dir, sizeof dir, "%s/%s", root, in);
        if (!mkdirs(dir)) { ed_msg("ft: cannot create directory"); return; }
        in[l - 1] = 0;
        snprintf(path, sizeof path, "%s/%s/index", root, in);
    } else {
        snprintf(path, sizeof path, "%s/%s", root, in);
        dir_of(path, dir, sizeof dir);
        if (!mkdirs(dir)) { ed_msg("ft: cannot create directory"); return; }
        if (is_dir(path)) strncat(path, "/index", sizeof path - strlen(path) - 1);
    }
    if (!exists(path)) {
        const char *t;
        t = base_of(in);
        if (!strcmp(t, "index")) { char d[PATHSZ]; dir_of(in, d, sizeof d); t = base_of(d); }
        if (!*t) t = in;
        fp = fopen(path, "wb");
        if (!fp) { ed_msg("ft: cannot create file"); return; }
        fprintf(fp, "title: %s\nstate:\ntags:\n\n", t);
        fclose(fp);
    }
    ed_find_file(path);
    ed_goto(ed_lines() - 1, 0);
}

/* ---- state ---- */

/* number of header lines: those before the first blank line */
static int header_len(void)
{
    int i, n = ed_lines();
    for (i = 0; i < n; i++)
        if (!ed_line(i)[0]) return i;
    return n;
}

static void set_state(const char *val)
{
    int h = header_len(), i, y = ed_y(), x = ed_x();
    char line[256];

    snprintf(line, sizeof line, val[0] ? "state: %s" : "state:", val);
    for (i = 0; i < h; i++) {
        if (!strncmp(ed_line(i), "state:", 6)) {
            ed_replace(i, 0, i, ed_line_len(i), line);
            ed_goto(y, x);
            return;
        }
    }
    strncat(line, "\n", sizeof line - strlen(line) - 1);
    if (h < ed_lines()) {                       /* before the blank line */
        ed_replace(h, 0, h, 0, line);
        ed_goto(y >= h ? y + 1 : y, x);
    } else {                                    /* header runs to eof */
        ed_goto(ed_lines() - 1, ed_line_len(ed_lines() - 1));
        ed_insert("\n");
        line[strlen(line) - 1] = 0;
        ed_insert(line);
        ed_goto(y, x);
    }
}

static void ft_todo(void)
{
    int h = header_len(), i;
    const char *cur = "";
    for (i = 0; i < h; i++) {
        if (!strncmp(ed_line(i), "state:", 6)) {
            cur = ed_line(i) + 6;
            while (*cur == ' ') cur++;
            break;
        }
    }
    if (!strcmp(cur, "TODO")) set_state("DONE");
    else if (!strcmp(cur, "DONE")) set_state("");
    else set_state("TODO");
    ed_msg("ft: state changed (unsaved)");
}

/* ---- agenda ---- */

/* print "path:1:title" for each file whose header has state == $ST.
 * header = lines before the first blank line (or all lines at eof). */
static const char *awk_prog =
    "function out() { if (h && s == st) print f \":1:\" t; h = 0 }\n"
    "FNR == 1 { out(); f = FILENAME; h = 1; t = \"\"; s = \"\" }\n"
    "h && /^$/ { out() }\n"
    "h && /^title:/ { t = substr($0, 7); sub(/^ +/, \"\", t) }\n"
    "h && /^state:/ { s = substr($0, 7); sub(/^ +/, \"\", s); sub(/ +$/, \"\", s) }\n"
    "END { out() }\n";

static void ft_agenda(void)
{
    char st[64], root[PATHSZ], cmd[4096], line[2048];
    char *out = NULL;
    size_t len = 0, cap = 0;
    FILE *p;

    if (!ed_prompt("state (empty = TODO): ", st, sizeof st)) return;
    if (!st[0]) snprintf(st, sizeof st, "TODO");
    if (strpbrk(st, "'\"\\$`")) { ed_msg("ft: bad state"); return; }
    root_dir(root, sizeof root);

    snprintf(cmd, sizeof cmd,
             "find '%s' -name .archive -prune -o -name .git -prune -o -type f "
             "-exec awk -v st='%s' '%s' {} + 2>/dev/null | sort",
             root, st, awk_prog);
    p = popen(cmd, "r");
    if (!p) { ed_msg("ft: cannot run find"); return; }
    while (fgets(line, sizeof line, p)) {
        size_t n = strlen(line);
        if (len + n + 1 > cap) {
            cap = (len + n + 1) * 2;
            out = (char *)realloc(out, cap);
            if (!out) { pclose(p); return; }
        }
        memcpy(out + len, line, n);
        len += n;
        out[len] = 0;
    }
    pclose(p);
    if (!out || !len) {
        ed_msg("ft: nothing found");
        free(out);
        return;
    }
    ed_buf_set(AGENDA, out);
    free(out);
    ed_show(AGENDA);
}

static void agenda_visit(void)
{
    char l[PATHSZ];
    char *c;
    snprintf(l, sizeof l, "%s", ed_line(ed_y()));
    c = strchr(l, ':');
    if (!c) return;
    *c = 0;
    ed_find_file(l);
}

/* ---- refile / archive ---- */

static int move_to(const char *abs, const char *destdir)
{
    char dest[2 * PATHSZ];
    if (!mkdirs(destdir)) { ed_msg("ft: cannot create destination"); return 0; }
    snprintf(dest, sizeof dest, "%s/%s", destdir, base_of(abs));
    if (exists(dest)) { ed_msg("ft: destination exists"); return 0; }
    if (rename(abs, dest)) { ed_msg("ft: move failed"); return 0; }
    ed_setfile(dest);
    ed_msg("ft: moved");
    return 1;
}

static void ft_refile(void)
{
    char abs[PATH_MAX], rel[PATH_MAX], in[PATHSZ], root[PATHSZ], dest[2 * PATHSZ];
    if (!cur_rel(abs, sizeof abs, rel, sizeof rel)) return;
    if (ed_modified()) { ed_msg("ft: save first (C-x C-s)"); return; }
    if (!ed_prompt("refile into (dir under root): ", in, sizeof in) || !in[0]) return;
    if (strstr(in, "..")) { ed_msg("ft: '..' not allowed"); return; }
    while (in[0] == '/') memmove(in, in + 1, strlen(in));
    root_dir(root, sizeof root);
    snprintf(dest, sizeof dest, "%s/%s", root, in);
    move_to(abs, dest);
}

static void ft_archive(void)
{
    char abs[PATH_MAX], rel[PATH_MAX], root[PATHSZ], sub[PATH_MAX], dest[2 * PATHSZ];
    if (!cur_rel(abs, sizeof abs, rel, sizeof rel)) return;
    if (ed_modified()) { ed_msg("ft: save first (C-x C-s)"); return; }
    if (!strncmp(rel, ".archive/", 9)) { ed_msg("ft: already archived"); return; }
    root_dir(root, sizeof root);
    dir_of(rel, sub, sizeof sub);
    if (sub[0]) snprintf(dest, sizeof dest, "%s/.archive/%s", root, sub);
    else snprintf(dest, sizeof dest, "%s/.archive", root);
    move_to(abs, dest);
}

void init(void)
{
    ed_defun("ft-open", ft_open);
    ed_defun("ft-new", ft_new);
    ed_defun("ft-todo", ft_todo);
    ed_defun("ft-agenda", ft_agenda);
    ed_defun("ft-refile", ft_refile);
    ed_defun("ft-archive", ft_archive);
    ed_bind(CC('o'), ft_open);
    ed_bind(CC('w'), ft_new);
    ed_bind(CC('t'), ft_todo);
    ed_bind(CC('a'), ft_agenda);
    ed_bind(CC('m'), ft_refile);
    ed_bind(CC('x'), ft_archive);
    ed_select_mode_set(AGENDA, 1);
    ed_bind_buf(AGENDA, C('m'), agenda_visit);
    ed_bind_buf(AGENDA, C('j'), agenda_visit);
}
