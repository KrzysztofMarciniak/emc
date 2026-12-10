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
 *   C-c o  ft-open      open the root directory (seeds example if root is new)
 *   C-c w  ft-new       create a node (math/algebra, or math/calculus/ for a
 *                       directory node) and open it
 *   C-c t  ft-todo      cycle state:  (none) -> TODO -> DONE -> (none)
 *   C-c a  ft-agenda    list nodes by state (default TODO), RET visits
 *   C-c m  ft-refile    move this node to another directory under root
 *   C-c x  ft-archive   move this node to root/.archive/, same relative path
 *   C-c f  ft-follow    follow file:... link at cursor
 *   C-c l  ft-link      insert file:... link at cursor (TAB completes files)
 *   C-c g  ft-tag       add a tag to current node's tags: header (TAB
 * completes) C-c s  ft-tags      search nodes by tag regex in a thread, RET
 * visits M-x    ft-example   create the Selenographia example outline (no
 * overwrite)
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "emc.h"

#define AGENDA "*ft-agenda*"
#define TAGS_BUF "*ft-tags*"
#define HL_LINK_TAG 101
#define VIRT_LINK_TAG 102

static int last_hl_mod          = -1;
static char last_hl_file[4096]  = "";
static int last_cur_y           = -1;
static int last_cur_x           = -1;
static int last_cur_mod         = -1;
static char last_cur_file[4096] = "";

static char* xstrdup(const char* s) {
        size_t n;
        char* p;
        if (!s) return NULL;
        n = strlen(s) + 1;
        p = (char*)malloc(n);
        if (p) memcpy(p, s, n);
        return p;
}

/* ---- paths ---- */

static int max_path(void) {
        int m = ed_get_max_path_length();
        return m > 0 ? m : PATH_MAX;
}

static void root_dir(char* out, int n) {
        const char *r = getenv("FT_ROOT"), *h = getenv("HOME");
        if (r && *r)
                snprintf(out, (size_t)n, "%s", r);
        else
                snprintf(out, (size_t)n, "%s/notes", h ? h : ".");
        { /* strip trailing slashes */
                int l = (int)strlen(out);
                while (l > 1 && out[l - 1] == '/') out[--l] = 0;
        }
}

static int is_dir(const char* p) {
        struct stat st;
        return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int exists(const char* p) {
        struct stat st;
        return stat(p, &st) == 0;
}

/* mkdir -p */
static int mkdirs(const char* path) {
        int sz  = max_path();
        char* t = (char*)malloc((size_t)sz);
        char* p;
        if (!t) return 0;
        snprintf(t, (size_t)sz, "%s", path);
        for (p = t + 1; *p; p++) {
                if (*p == '/') {
                        *p = 0;
                        if (mkdir(t, 0777) && errno != EEXIST) {
                                free(t);
                                return 0;
                        }
                        *p = '/';
                }
        }
        if (mkdir(t, 0777) && errno != EEXIST) {
                free(t);
                return 0;
        }
        free(t);
        return 1;
}

/* directory part of path: "a/b/c" -> "a/b" */
static void dir_of(const char* path, char* out, int n) {
        const char* s = strrchr(path, '/');
        int l         = s ? (int)(s - path) : 0;
        if (l >= n) l = n > 0 ? n - 1 : 0;
        if (n > 0) {
                memcpy(out, path, (size_t)l);
                out[l] = 0;
        }
}

static const char* base_of(const char* path) {
        const char* s = strrchr(path, '/');
        return s ? s + 1 : path;
}

/* current file as a real path that must live under root; rel gets the part
 * after root/. returns 1 on success. */
static int cur_rel(char* abs, int an, char* rel, int rn) {
        int sz      = max_path(), l;
        char* root  = (char*)malloc((size_t)sz);
        char* rroot = (char*)malloc((size_t)sz);
        char* rfile = (char*)malloc((size_t)sz);
        if (!root || !rroot || !rfile) {
                free(root);
                free(rroot);
                free(rfile);
                return 0;
        }
        root_dir(root, sz);
        if (!ed_file()[0] || !realpath(ed_file(), rfile)) {
                ed_msg("ft: buffer has no file on disk (save it first)");
                free(root);
                free(rroot);
                free(rfile);
                return 0;
        }
        if (!realpath(root, rroot)) {
                ed_msg("ft: root does not exist");
                free(root);
                free(rroot);
                free(rfile);
                return 0;
        }
        l = (int)strlen(rroot);
        if (strncmp(rfile, rroot, (size_t)l) || rfile[l] != '/') {
                ed_msg("ft: file is not under the ft root");
                free(root);
                free(rroot);
                free(rfile);
                return 0;
        }
        snprintf(abs, (size_t)an, "%s", rfile);
        snprintf(rel, (size_t)rn, "%s", rfile + l + 1);
        free(root);
        free(rroot);
        free(rfile);
        return 1;
}

/* ---- example outline ---- */

static const char* index_note =
    "title: Selenographia, sive Lunae descriptio\n"
    "state:\n"
    "tags: astronomy moon history books selenography\n"
    "\n"
    "Selenographia, sive Lunae descriptio (Selenography, or a "
    "Description of the Moon) is a landmark work in the history "
    "of lunar astronomy.\n"
    "\n"
    "Written by Johannes Hevelius and printed in 1647, it contains "
    "a detailed map of the Moon based on his personal observations.\n"
    "\n"
    "The work is an important milestone in the development of "
    "lunar cartography and the systematic description of the "
    "Moon's surface.\n"
    "\n"
    "Author: Johannes Hevelius\n"
    "Publication: 1647\n"
    "Place: Danzig (modern-day Gdansk, Poland)\n"
    "Subject: Lunar astronomy and cartography\n"
    "\n"
    "See the child nodes for the work's contents, its relationship "
    "to earlier lunar observations, surviving copies and sources:\n"
    "- file:./contents-and-criticism-of-galileo\n"
    "- file:./surviving-copies\n"
    "- file:./sources-and-license\n";

static const char* galileo_note =
    "title: Contents and criticism of Galileo Galilei's previous efforts\n"
    "state:\n"
    "tags: astronomy moon galileo history\n"
    "\n"
    "Hevelius compared his own observations and representations "
    "of the Moon with earlier work by Galileo Galilei.\n"
    "\n"
    "He considered the quality of Galileo's lunar illustrations "
    "in Sidereus nuncius (1610) insufficient.\n"
    "\n"
    "He presented his own observations as a more detailed "
    "description of the lunar surface.\n"
    "\n"
    "The work was dedicated to King Ladislaus IV of Poland.\n"
    "\n"
    "Together with Riccioli and Grimaldi's Almagestum Novum, "
    "Selenographia became a standard work on the Moon for "
    "more than a century.\n";

static const char* copies_note =
    "title: Surviving copies\n"
    "state:\n"
    "tags: books libraries manuscripts history\n"
    "\n"
    "Several copies of Selenographia have survived.\n"
    "\n"
    "Known collections include:\n"
    "\n"
    "- Bibliotheque nationale de France\n"
    "- Library of the Polish Academy of Sciences\n"
    "- Stillman Drake Collection, Thomas Fisher Rare Books "
    "Library, University of Toronto\n"
    "- Gunnerus Library, Norwegian University of Science and "
    "Technology, Trondheim\n"
    "\n"
    "A copy formerly owned by Friedrich Simon Archenhold "
    "returned to the Archenhold Observatory in Berlin in "
    "November 2026.\n";

static const char* sources_note =
    "title: Sources and license\n"
    "state:\n"
    "tags: sources wikipedia license cc-by-sa\n"
    "\n"
    "PRIMARY SOURCE\n"
    "\n"
    "Wikipedia contributors.\n"
    "Selenographia, sive Lunae descriptio.\n"
    "\n"
    "https://en.wikipedia.org/wiki/"
    "Selenographia,_sive_Lunae_descriptio\n"
    "\n"
    "Retrieved: 2026-12-07\n"
    "\n"
    "LICENSE\n"
    "\n"
    "The source article's text is available under the "
    "Creative Commons Attribution-ShareAlike 4.0 International "
    "License (CC BY-SA 4.0).\n"
    "\n"
    "https://creativecommons.org/licenses/by-sa/4.0/\n"
    "\n"
    "CHANGES\n"
    "\n"
    "This note is an adapted and reorganized summary of the "
    "Wikipedia article. The material has been paraphrased and "
    "organized into separate FT nodes.\n"
    "\n"
    "Attribution is provided to Wikipedia contributors and "
    "the original article above.\n"
    "\n"
    "Adaptations of the CC BY-SA material are distributed "
    "under the same CC BY-SA 4.0 license.\n";

static int write_node(const char* path, const char* content) {
        FILE* fp;
        size_t len = strlen(content);

        if (exists(path)) return 1;

        fp = fopen(path, "wb");
        if (!fp) return 0;

        if (fwrite(content, 1, len, fp) != len) {
                fclose(fp);
                remove(path);
                return 0;
        }

        if (fclose(fp)) {
                remove(path);
                return 0;
        }

        return 1;
}

static int create_example_outline(const char* root, char* out_index,
                                  int out_sz) {
        int sz = max_path(), ok = 1;
        char* dir  = (char*)malloc((size_t)sz * 2);
        char* path = (char*)malloc((size_t)sz * 2);

        if (!dir || !path) {
                free(dir);
                free(path);
                return 0;
        }

        snprintf(dir, (size_t)sz * 2, "%s/selenographia-sive-lunae-descriptio",
                 root);
        if (!mkdirs(dir)) {
                free(dir);
                free(path);
                return 0;
        }

        snprintf(path, (size_t)sz * 2, "%s/index", dir);
        if (!write_node(path, index_note)) ok = 0;
        if (out_index && out_sz > 0)
                snprintf(out_index, (size_t)out_sz, "%s", path);

        snprintf(path, (size_t)sz * 2, "%s/contents-and-criticism-of-galileo",
                 dir);
        if (!write_node(path, galileo_note)) ok = 0;

        snprintf(path, (size_t)sz * 2, "%s/surviving-copies", dir);
        if (!write_node(path, copies_note)) ok = 0;

        snprintf(path, (size_t)sz * 2, "%s/sources-and-license", dir);
        if (!write_node(path, sources_note)) ok = 0;

        free(dir);
        free(path);
        return ok;
}

static int ensure_root(char* root, int root_sz, int* created_new) {
        int existed = is_dir(root);
        (void)root_sz;
        if (created_new) *created_new = 0;

        if (!existed) {
                if (!mkdirs(root)) return 0;
                if (create_example_outline(root, NULL, 0) && created_new)
                        *created_new = 1;
        }
        return 1;
}

static void ft_example(void) {
        int sz     = max_path();
        char* root = (char*)malloc((size_t)sz);
        char* idx  = (char*)malloc((size_t)sz * 2);
        if (!root || !idx) {
                free(root);
                free(idx);
                return;
        }

        root_dir(root, sz);
        if (!mkdirs(root)) {
                ed_msg("ft-example: cannot create root");
                free(root);
                free(idx);
                return;
        }

        if (!create_example_outline(root, idx, sz * 2)) {
                ed_msg("ft-example: some nodes could not be created");
                free(root);
                free(idx);
                return;
        }

        ed_find_file(idx);
        ed_msg("ft-example: outline ready");
        free(root);
        free(idx);
}

/* ---- open / new ---- */

static void ft_open(void) {
        int sz = max_path(), seeded = 0;
        char* root = (char*)malloc((size_t)sz);
        char* p    = (char*)malloc((size_t)sz + 4);
        if (!root || !p) {
                free(root);
                free(p);
                return;
        }

        root_dir(root, sz);
        if (!ensure_root(root, sz, &seeded)) {
                ed_msg("ft: cannot create root");
                free(root);
                free(p);
                return;
        }
        if (seeded) ed_msg("ft: created root with Selenographia example");

        snprintf(p, (size_t)sz + 4, "%s/", root);
        ed_find_file(p);
        free(root);
        free(p);
}

static void ft_new(void) {
        int sz = max_path(), seeded = 0;
        char* in   = (char*)malloc((size_t)sz);
        char* root = (char*)malloc((size_t)sz);
        char* path = (char*)malloc((size_t)sz * 2);
        char* dir  = (char*)malloc((size_t)sz * 2);
        FILE* fp;
        int l;

        if (!in || !root || !path || !dir) {
                free(in);
                free(root);
                free(path);
                free(dir);
                return;
        }
        if (!ed_prompt("new node (a/b/name, a/b/ = directory node): ", in,
                       sz) ||
            !in[0]) {
                free(in);
                free(root);
                free(path);
                free(dir);
                return;
        }
        root_dir(root, sz);
        if (!ensure_root(root, sz, &seeded)) {
                ed_msg("ft: cannot create root");
                free(in);
                free(root);
                free(path);
                free(dir);
                return;
        }
        while (in[0] == '/') memmove(in, in + 1, strlen(in));
        if (strstr(in, "..")) {
                ed_msg("ft: '..' not allowed");
                free(in);
                free(root);
                free(path);
                free(dir);
                return;
        }
        l = (int)strlen(in);

        if (l && in[l - 1] == '/') { /* directory node */
                snprintf(dir, (size_t)sz * 2, "%s/%s", root, in);
                if (!mkdirs(dir)) {
                        ed_msg("ft: cannot create directory");
                        free(in);
                        free(root);
                        free(path);
                        free(dir);
                        return;
                }
                in[l - 1] = 0;
                snprintf(path, (size_t)sz * 2, "%s/%s/index", root, in);
        } else {
                snprintf(path, (size_t)sz * 2, "%s/%s", root, in);
                dir_of(path, dir, sz * 2);
                if (!mkdirs(dir)) {
                        ed_msg("ft: cannot create directory");
                        free(in);
                        free(root);
                        free(path);
                        free(dir);
                        return;
                }
                if (is_dir(path))
                        strncat(path, "/index",
                                (size_t)sz * 2 - strlen(path) - 1);
        }
        if (!exists(path)) {
                const char* t = base_of(in);
                if (!strcmp(t, "index")) {
                        char* d = (char*)malloc((size_t)sz);
                        if (d) {
                                dir_of(in, d, sz);
                                t  = base_of(d);
                                fp = fopen(path, "wb");
                                free(d);
                        } else
                                fp = fopen(path, "wb");
                } else {
                        fp = fopen(path, "wb");
                }
                if (!*t) t = in;
                if (!fp) {
                        ed_msg("ft: cannot create file");
                        free(in);
                        free(root);
                        free(path);
                        free(dir);
                        return;
                }
                fprintf(fp, "title: %s\nstate:\ntags:\n\n", t);
                fclose(fp);
        }
        ed_find_file(path);
        ed_goto(ed_lines() - 1, 0);
        free(in);
        free(root);
        free(path);
        free(dir);
}

/* ---- links ---- */

static int is_link_char(char c) {
        return c && c != ' ' && c != '\t' && c != ')' && c != ']' && c != '>' &&
               c != '"' && c != '\'';
}

static int find_link_span(const char* line, int len, int at_x, int* tok_start,
                          int* tok_end, int* tgt_start, int* tgt_end) {
        int i = 0;
        while (i + 5 <= len) {
                if (strncmp(line + i, "file:", 5) == 0 &&
                    (i == 0 || !is_link_char(line[i - 1]))) {
                        int s  = i;
                        int ts = i + 5;
                        int te = ts;
                        while (te < len && is_link_char(line[te])) te++;
                        if (te > ts) {
                                if (at_x < 0 || (at_x >= s && at_x <= te)) {
                                        *tok_start = s;
                                        *tok_end   = te;
                                        *tgt_start = ts;
                                        *tgt_end   = te;
                                        return 1;
                                }
                        }
                        i = te;
                } else {
                        i++;
                }
        }
        return 0;
}

static int resolve_link(const char* target, char* out, int n) {
        int sz     = max_path();
        char* root = (char*)malloc((size_t)sz);
        char* cur  = (char*)malloc((size_t)sz);
        char* dir  = (char*)malloc((size_t)sz);
        if (!root || !cur || !dir) {
                free(root);
                free(cur);
                free(dir);
                return 0;
        }
        if (!*target || strstr(target, "..")) {
                free(root);
                free(cur);
                free(dir);
                return 0;
        }
        if (!strncmp(target, "./", 2)) {
                if (!ed_file()[0]) {
                        free(root);
                        free(cur);
                        free(dir);
                        return 0;
                }
                snprintf(cur, (size_t)sz, "%s", ed_file());
                dir_of(cur, dir, sz);
                if (dir[0])
                        snprintf(out, (size_t)n, "%s/%s", dir, target + 2);
                else
                        snprintf(out, (size_t)n, "%s", target + 2);
        } else {
                root_dir(root, sz);
                while (*target == '/') target++;
                snprintf(out, (size_t)n, "%s/%s", root, target);
        }
        if (is_dir(out)) strncat(out, "/index", (size_t)n - strlen(out) - 1);
        free(root);
        free(cur);
        free(dir);
        return 1;
}

static void refresh_hover_hint(void) {
        int y = ed_y(), x = ed_x(), len = ed_line_len(y);
        const char* line = ed_line(y);
        int ts, te, gs, ge;
        int sz       = max_path();
        char* target = (char*)malloc((size_t)sz);
        char* path   = (char*)malloc((size_t)sz * 2);
        char* vtext  = (char*)malloc((size_t)sz * 2 + 64);

        ed_virt_clear(VIRT_LINK_TAG);
        if (!target || !path || !vtext) {
                free(target);
                free(path);
                free(vtext);
                return;
        }

        if (find_link_span(line, len, x, &ts, &te, &gs, &ge) && ge - gs > 0 &&
            ge - gs < sz) {
                memcpy(target, line + gs, (size_t)(ge - gs));
                target[ge - gs] = 0;
                if (!resolve_link(target, path, sz * 2)) {
                        snprintf(vtext, (size_t)sz * 2 + 64,
                                 " -> [invalid path] (C-c f)");
                        ed_virt_add(VIRT_LINK_TAG, y, te, vtext, NULL);
                } else if (!exists(path)) {
                        snprintf(vtext, (size_t)sz * 2 + 64,
                                 " -> %s [missing] (C-c f)", path);
                        ed_virt_add(VIRT_LINK_TAG, y, te, vtext, NULL);
                } else {
                        snprintf(vtext, (size_t)sz * 2 + 64, " -> %s (C-c f)",
                                 path);
                        ed_virt_add(VIRT_LINK_TAG, y, te, vtext, NULL);
                }
        }

        free(target);
        free(path);
        free(vtext);
}

static void refresh_link_highlights(void) {
        int y, nlines = ed_lines();
        int sz       = max_path();
        char* target = (char*)malloc((size_t)sz);
        char* path   = (char*)malloc((size_t)sz * 2);
        if (!target || !path) {
                free(target);
                free(path);
                return;
        }

        ed_hl_clear(HL_LINK_TAG);
        for (y = 0; y < nlines; y++) {
                const char* line = ed_line(y);
                int len          = ed_line_len(y);
                int pos          = 0;
                while (pos < len) {
                        int ts, te, gs, ge;
                        const char* sub = line + pos;
                        int sub_len     = len - pos;
                        int found       = 0;
                        int k           = 0;
                        while (k + 5 <= sub_len) {
                                if (strncmp(sub + k, "file:", 5) == 0 &&
                                    (pos + k == 0 ||
                                     !is_link_char(line[pos + k - 1]))) {
                                        ts = pos + k;
                                        gs = ts + 5;
                                        ge = gs;
                                        while (ge < len &&
                                               is_link_char(line[ge]))
                                                ge++;
                                        te = ge;
                                        if (ge > gs) found = 1;
                                        break;
                                }
                                k++;
                        }
                        if (!found) break;
                        if (ge - gs < sz) {
                                memcpy(target, line + gs, (size_t)(ge - gs));
                                target[ge - gs] = 0;
                                if (resolve_link(target, path, sz * 2) &&
                                    exists(path))
                                        ed_hl_add(HL_LINK_TAG, y, ts, te,
                                                  "4;36");
                                else
                                        ed_hl_add(HL_LINK_TAG, y, ts, te,
                                                  "4;31");
                        }
                        pos = te;
                }
        }
        free(target);
        free(path);
}

static void on_idle(void) {
        int mod       = ed_modcount();
        int y         = ed_y();
        int x         = ed_x();
        const char* f = ed_file();

        if (mod != last_hl_mod || strcmp(f, last_hl_file) != 0) {
                last_hl_mod = mod;
                snprintf(last_hl_file, sizeof last_hl_file, "%s", f);
                refresh_link_highlights();
        }

        if (mod != last_cur_mod || y != last_cur_y || x != last_cur_x ||
            strcmp(f, last_cur_file) != 0) {
                last_cur_mod = mod;
                last_cur_y   = y;
                last_cur_x   = x;
                snprintf(last_cur_file, sizeof last_cur_file, "%s", f);
                refresh_hover_hint();
        }
}

static void ft_follow(void) {
        int y = ed_y(), x = ed_x(), len = ed_line_len(y);
        const char* line = ed_line(y);
        int ts, te, gs, ge;
        int sz       = max_path();
        char* target = (char*)malloc((size_t)sz);
        char* path   = (char*)malloc((size_t)sz * 2);

        if (!target || !path) {
                free(target);
                free(path);
                return;
        }
        if (!find_link_span(line, len, x, &ts, &te, &gs, &ge)) {
                ed_msg("ft: no file: link at point");
                free(target);
                free(path);
                return;
        }
        if (ge - gs <= 0 || ge - gs >= sz) {
                ed_msg("ft: invalid link");
                free(target);
                free(path);
                return;
        }
        memcpy(target, line + gs, (size_t)(ge - gs));
        target[ge - gs] = 0;

        if (!resolve_link(target, path, sz * 2)) {
                ed_msg("ft: bad link path");
                free(target);
                free(path);
                return;
        }
        if (!exists(path)) {
                ed_msg("ft: target does not exist (use C-c w to create)");
                free(target);
                free(path);
                return;
        }
        ed_find_file(path);
        free(target);
        free(path);
}

static void ft_link(void) {
        int sz    = max_path();
        char* in  = (char*)malloc((size_t)sz);
        char* buf = (char*)malloc((size_t)sz + 16);
        if (!in || !buf) {
                free(in);
                free(buf);
                return;
        }

        if (!ed_prompt_c("link target (TAB to complete): ", in, sz,
                         ed_gen_files) ||
            !in[0]) {
                free(in);
                free(buf);
                return;
        }
        if (strstr(in, "..")) {
                ed_msg("ft: '..' not allowed");
                free(in);
                free(buf);
                return;
        }
        while (in[0] == '/') memmove(in, in + 1, strlen(in));
        snprintf(buf, (size_t)sz + 16, "file:%s", in);
        ed_insert(buf);
        last_hl_mod  = -1;
        last_cur_mod = -1;
        refresh_link_highlights();
        refresh_hover_hint();
        free(in);
        free(buf);
}

/* ---- state & tags ---- */

static int header_len(void) {
        int i, n = ed_lines();
        for (i = 0; i < n; i++)
                if (!ed_line(i)[0]) return i;
        return n;
}

static void set_state(const char* val) {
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
        if (h < ed_lines()) {
                ed_replace(h, 0, h, 0, line);
                ed_goto(y >= h ? y + 1 : y, x);
        } else {
                ed_goto(ed_lines() - 1, ed_line_len(ed_lines() - 1));
                ed_insert("\n");
                line[strlen(line) - 1] = 0;
                ed_insert(line);
                ed_goto(y, x);
        }
}

static void ft_todo(void) {
        int h           = header_len(), i;
        const char* cur = "";
        for (i = 0; i < h; i++) {
                if (!strncmp(ed_line(i), "state:", 6)) {
                        cur = ed_line(i) + 6;
                        while (*cur == ' ') cur++;
                        break;
                }
        }
        if (!strcmp(cur, "TODO"))
                set_state("DONE");
        else if (!strcmp(cur, "DONE"))
                set_state("");
        else
                set_state("TODO");
        ed_msg("ft: state changed (unsaved)");
}

static int line_has_tag_token(const char* s, const char* tag) {
        size_t tlen   = strlen(tag);
        const char* p = s;
        if (!tlen) return 0;
        while (*p) {
                while (*p && isspace((unsigned char)*p)) p++;
                if (!*p) break;
                const char* q = p;
                while (*q && !isspace((unsigned char)*q)) q++;
                if ((size_t)(q - p) == tlen && strncmp(p, tag, tlen) == 0)
                        return 1;
                p = q;
        }
        return 0;
}

/* Find tags: line in current buffer (header first, then fallback scan) and
 * append space-separated tag at the end of that line. */
static void add_tag_to_header(const char* tag) {
        int h = header_len(), n = ed_lines(), i, y = ed_y(), x = ed_x();
        int tag_line = -1;

        for (i = 0; i < h; i++) {
                if (!strncmp(ed_line(i), "tags:", 5)) {
                        tag_line = i;
                        break;
                }
        }
        if (tag_line < 0) {
                for (i = 0; i < n; i++) {
                        if (!strncmp(ed_line(i), "tags:", 5)) {
                                tag_line = i;
                                break;
                        }
                }
        }

        if (tag_line >= 0) {
                const char* ln  = ed_line(tag_line);
                int llen        = ed_line_len(tag_line);
                const char* val = ln + 5;
                size_t cur_len  = strlen(ln);
                char* next      = (char*)malloc(cur_len + strlen(tag) + 4);
                if (!next) return;

                if (line_has_tag_token(val, tag)) {
                        ed_msg("ft: tag already present");
                        free(next);
                        return;
                }

                snprintf(next, cur_len + strlen(tag) + 4, "%s", ln);
                {
                        size_t l = strlen(next);
                        while (l > 5 && isspace((unsigned char)next[l - 1]))
                                next[--l] = 0;
                        if (l > 5)
                                snprintf(next + l, strlen(tag) + 3, " %s", tag);
                        else
                                snprintf(next + l, strlen(tag) + 4, " %s", tag);
                }

                ed_replace(tag_line, 0, tag_line, llen, next);
                ed_goto(y, x);
                free(next);
                ed_msg("ft: tag added (unsaved)");
                return;
        }

        {
                char* next = (char*)malloc(strlen(tag) + 16);
                if (!next) return;
                snprintf(next, strlen(tag) + 16, "tags: %s\n", tag);
                if (h < n) {
                        ed_replace(h, 0, h, 0, next);
                        ed_goto(y >= h ? y + 1 : y, x);
                } else {
                        int last = n > 0 ? n - 1 : 0;
                        ed_goto(last, ed_line_len(last));
                        ed_insert("\n");
                        next[strlen(next) - 1] = 0;
                        ed_insert(next);
                        ed_goto(y, x);
                }
                free(next);
                ed_msg("ft: tags line added (unsaved)");
        }
}

/* Collect unique tags across $FT_ROOT for TAB completion in ft-tag. */
static void collect_tags_from_dir(const char* dir, char*** pool, int* count,
                                  int* cap) {
        DIR* d = opendir(dir);
        struct dirent* ent;
        int sz    = max_path();
        char* sub = (char*)malloc((size_t)sz * 2);
        if (!d || !sub) {
                free(sub);
                if (d) closedir(d);
                return;
        }

        while ((ent = readdir(d)) != NULL) {
                if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..") ||
                    !strcmp(ent->d_name, ".archive") ||
                    !strcmp(ent->d_name, ".git"))
                        continue;
                snprintf(sub, (size_t)sz * 2, "%s/%s", dir, ent->d_name);
                if (is_dir(sub)) {
                        collect_tags_from_dir(sub, pool, count, cap);
                } else {
                        FILE* fp = fopen(sub, "rb");
                        char line[2048];
                        if (!fp) continue;
                        while (fgets(line, sizeof line, fp)) {
                                size_t l = strlen(line);
                                while (l > 0 && (line[l - 1] == '\n' ||
                                                 line[l - 1] == '\r'))
                                        line[--l] = 0;
                                if (!line[0]) break;
                                if (!strncmp(line, "tags:", 5)) {
                                        char* p = line + 5;
                                        while (*p) {
                                                while (
                                                    *p &&
                                                    isspace((unsigned char)*p))
                                                        p++;
                                                if (!*p) break;
                                                char* q = p;
                                                while (
                                                    *q &&
                                                    !isspace((unsigned char)*q))
                                                        q++;
                                                size_t tlen = (size_t)(q - p);
                                                int seen    = 0, k;
                                                for (k = 0; k < *count; k++) {
                                                        if (strlen(
                                                                (*pool)[k]) ==
                                                                tlen &&
                                                            strncmp((*pool)[k],
                                                                    p, tlen) ==
                                                                0) {
                                                                seen = 1;
                                                                break;
                                                        }
                                                }
                                                if (!seen && tlen > 0) {
                                                        if (*count >= *cap) {
                                                                int ncap =
                                                                    *cap
                                                                        ? (*cap *
                                                                           2)
                                                                        : 64;
                                                                char** np = (char**)realloc(
                                                                    *pool,
                                                                    (size_t)ncap *
                                                                        sizeof(
                                                                            char*));
                                                                if (!np) break;
                                                                *pool = np;
                                                                *cap  = ncap;
                                                        }
                                                        char* tok =
                                                            (char*)malloc(tlen +
                                                                          1);
                                                        if (tok) {
                                                                memcpy(tok, p,
                                                                       tlen);
                                                                tok[tlen] = 0;
                                                                (*pool)[(
                                                                    *count)++] =
                                                                    tok;
                                                        }
                                                }
                                                p = q;
                                        }
                                        break;
                                }
                        }
                        fclose(fp);
                }
        }
        free(sub);
        closedir(d);
}

static char** g_tag_pool = NULL;
static int g_tag_count   = 0;
static int g_tag_cap     = 0;

static void gen_existing_tags(const char* text, void (*add)(const char*)) {
        int i;
        (void)text;
        for (i = 0; i < g_tag_count; i++) add(g_tag_pool[i]);
}

static void free_tag_pool(void) {
        int i;
        for (i = 0; i < g_tag_count; i++) free(g_tag_pool[i]);
        free(g_tag_pool);
        g_tag_pool  = NULL;
        g_tag_count = 0;
        g_tag_cap   = 0;
}

static void ft_tag(void) {
        int sz = max_path();
        char tag[256];
        char* root = (char*)malloc((size_t)sz);

        free_tag_pool();
        if (root) {
                root_dir(root, sz);
                if (is_dir(root))
                        collect_tags_from_dir(root, &g_tag_pool, &g_tag_count,
                                              &g_tag_cap);
                free(root);
        }
        if (!ed_prompt_c("add tag (TAB for existing): ", tag, sizeof tag,
                         gen_existing_tags)) {
                free_tag_pool();
                return;
        }
        free_tag_pool();

        {
                char *s = tag, *e;
                while (*s && isspace((unsigned char)*s)) s++;
                e = s + strlen(s);
                while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
                if (!*s) return;
                add_tag_to_header(s);
        }
}

/* ---- threaded regex tag search ---- */

typedef struct {
        char* root;
        char* pattern;
        char* result;
        char errbuf[256];
        int err;
} TagSearch;

static int tags_line_matches_regex(const char* tags_line, const regex_t* re) {
        const char* p = tags_line;
        while (*p) {
                while (*p && isspace((unsigned char)*p)) p++;
                if (!*p) break;
                const char* q = p;
                while (*q && !isspace((unsigned char)*q)) q++;
                size_t tlen = (size_t)(q - p);
                char* tok   = (char*)malloc(tlen + 1);
                if (tok) {
                        int rc;
                        memcpy(tok, p, tlen);
                        tok[tlen] = 0;
                        rc        = regexec(re, tok, 0, NULL, 0);
                        free(tok);
                        if (rc == 0) return 1;
                }
                p = q;
        }
        return 0;
}

static void scan_dir_for_tag_regex(const char* dir, const regex_t* re,
                                   char** out, size_t* len, size_t* cap) {
        DIR* d = opendir(dir);
        struct dirent* ent;
        if (!d) return;

        while ((ent = readdir(d)) != NULL) {
                if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..") ||
                    !strcmp(ent->d_name, ".archive") ||
                    !strcmp(ent->d_name, ".git"))
                        continue;

                size_t dlen = strlen(dir), nlen = strlen(ent->d_name);
                char* sub = (char*)malloc(dlen + nlen + 2);
                if (!sub) continue;
                snprintf(sub, dlen + nlen + 2, "%s/%s", dir, ent->d_name);

                if (is_dir(sub)) {
                        scan_dir_for_tag_regex(sub, re, out, len, cap);
                } else {
                        FILE* fp = fopen(sub, "rb");
                        if (fp) {
                                char line[2048];
                                char title[512]      = "";
                                char tags_line[1024] = "";
                                while (fgets(line, sizeof line, fp)) {
                                        size_t l = strlen(line);
                                        while (l > 0 && (line[l - 1] == '\n' ||
                                                         line[l - 1] == '\r'))
                                                line[--l] = 0;
                                        if (!line[0]) break;
                                        if (!strncmp(line, "title:", 6)) {
                                                const char* t = line + 6;
                                                while (*t == ' ') t++;
                                                snprintf(title, sizeof title,
                                                         "%s", t);
                                        } else if (!strncmp(line, "tags:", 5)) {
                                                const char* g = line + 5;
                                                while (*g == ' ') g++;
                                                snprintf(tags_line,
                                                         sizeof tags_line, "%s",
                                                         g);
                                        }
                                }
                                fclose(fp);

                                if (tags_line[0] &&
                                    tags_line_matches_regex(tags_line, re)) {
                                        char entry[2048];
                                        snprintf(entry, sizeof entry,
                                                 "%s:1: [%s] %s\n", sub,
                                                 tags_line, title);
                                        size_t elen = strlen(entry);
                                        if (*len + elen + 1 > *cap) {
                                                size_t ncap =
                                                    (*cap ? *cap : 4096) * 2;
                                                while (ncap < *len + elen + 1)
                                                        ncap *= 2;
                                                char* nout =
                                                    (char*)realloc(*out, ncap);
                                                if (nout) {
                                                        *out = nout;
                                                        *cap = ncap;
                                                } else {
                                                        elen = 0;
                                                }
                                        }
                                        if (elen > 0) {
                                                memcpy(*out + *len, entry,
                                                       elen);
                                                *len += elen;
                                                (*out)[*len] = 0;
                                        }
                                }
                        }
                }
                free(sub);
        }
        closedir(d);
}

static void tag_search_work(void* arg) {
        TagSearch* ts = (TagSearch*)arg;
        regex_t re;
        int rc;
        size_t len = 0, cap = 4096;
        char* out;

        rc = regcomp(&re, ts->pattern, REG_EXTENDED | REG_NOSUB);
        if (rc != 0) {
                regerror(rc, &re, ts->errbuf, sizeof ts->errbuf);
                ts->err = 1;
                return;
        }

        out = (char*)malloc(cap);
        if (!out) {
                regfree(&re);
                snprintf(ts->errbuf, sizeof ts->errbuf, "out of memory");
                ts->err = 1;
                return;
        }
        out[0] = 0;
        scan_dir_for_tag_regex(ts->root, &re, &out, &len, &cap);
        regfree(&re);

        ts->result = out;
        ts->err    = 0;
}

static void tag_search_done(void* arg) {
        TagSearch* ts = (TagSearch*)arg;
        if (ts->err) {
                char msg[320];
                snprintf(msg, sizeof msg, "ft: tag regex error: %s",
                         ts->errbuf);
                ed_msg(msg);
        } else if (ts->result && ts->result[0]) {
                ed_buf_set(TAGS_BUF, ts->result);
                ed_show(TAGS_BUF);
                ed_msg("ft: tag regex search complete");
        } else {
                ed_msg("ft: no tags matched regex");
        }
        free(ts->result);
        free(ts->root);
        free(ts->pattern);
        free(ts);
}

static void ft_tags(void) {
        int sz = max_path();
        char pat[256];
        if (!ed_prompt("tag regex: ", pat, sizeof pat) || !pat[0]) return;

        TagSearch* ts = (TagSearch*)calloc(1, sizeof *ts);
        if (!ts) return;
        ts->root    = (char*)malloc((size_t)sz);
        ts->pattern = xstrdup(pat);
        if (!ts->root || !ts->pattern) {
                free(ts->root);
                free(ts->pattern);
                free(ts);
                return;
        }
        root_dir(ts->root, sz);
        if (!is_dir(ts->root)) {
                ed_msg("ft: root directory does not exist");
                free(ts->root);
                free(ts->pattern);
                free(ts);
                return;
        }
        if (!ed_thread(tag_search_work, ts, tag_search_done)) {
                ed_msg("ft: failed to start tag search thread");
                free(ts->root);
                free(ts->pattern);
                free(ts);
                return;
        }
        ed_msg("ft: searching tags by regex in background...");
}

/* ---- agenda ---- */

static const char* awk_prog =
    "function out() { if (h && s == st) print f \":1:\" t; h = 0 }\n"
    "FNR == 1 { out(); f = FILENAME; h = 1; t = \"\"; s = \"\" }\n"
    "h && /^$/ { out() }\n"
    "h && /^title:/ { t = substr($0, 7); sub(/^ +/, \"\", t) }\n"
    "h && /^state:/ { s = substr($0, 7); sub(/^ +/, \"\", s); sub(/ +$/, \"\", "
    "s) }\n"
    "END { out() }\n";

static void ft_agenda(void) {
        int sz = max_path();
        char st[64];
        char* root = (char*)malloc((size_t)sz);
        char* cmd  = (char*)malloc((size_t)sz * 4 + 512);
        char line[2048];
        char* out  = NULL;
        size_t len = 0, cap = 0;
        FILE* p;

        if (!root || !cmd) {
                free(root);
                free(cmd);
                return;
        }
        if (!ed_prompt("state (empty = TODO): ", st, sizeof st)) {
                free(root);
                free(cmd);
                return;
        }
        if (!st[0]) snprintf(st, sizeof st, "TODO");
        if (strpbrk(st, "'\"\\$`")) {
                ed_msg("ft: bad state");
                free(root);
                free(cmd);
                return;
        }
        root_dir(root, sz);

        snprintf(
            cmd, (size_t)sz * 4 + 512,
            "find '%s' -name .archive -prune -o -name .git -prune -o -type f "
            "-exec awk -v st='%s' '%s' {} + 2>/dev/null | sort",
            root, st, awk_prog);
        p = popen(cmd, "r");
        if (!p) {
                ed_msg("ft: cannot run find");
                free(root);
                free(cmd);
                return;
        }
        while (fgets(line, sizeof line, p)) {
                size_t n = strlen(line);
                if (len + n + 1 > cap) {
                        cap = (len + n + 1) * 2;
                        out = (char*)realloc(out, cap);
                        if (!out) {
                                pclose(p);
                                free(root);
                                free(cmd);
                                return;
                        }
                }
                memcpy(out + len, line, n);
                len += n;
                out[len] = 0;
        }
        pclose(p);
        free(root);
        free(cmd);
        if (!out || !len) {
                ed_msg("ft: nothing found");
                free(out);
                return;
        }
        ed_buf_set(AGENDA, out);
        free(out);
        ed_show(AGENDA);
}

static void agenda_visit(void) {
        int sz  = max_path();
        char* l = (char*)malloc((size_t)sz);
        char* c;
        if (!l) return;
        snprintf(l, (size_t)sz, "%s", ed_line(ed_y()));
        c = strchr(l, ':');
        if (!c) {
                free(l);
                return;
        }
        *c = 0;
        ed_find_file(l);
        free(l);
}

/* ---- refile / archive ---- */

static int move_to(const char* abs, const char* destdir) {
        int sz     = max_path();
        char* dest = (char*)malloc((size_t)sz * 2);
        if (!dest) return 0;
        if (!mkdirs(destdir)) {
                ed_msg("ft: cannot create destination");
                free(dest);
                return 0;
        }
        snprintf(dest, (size_t)sz * 2, "%s/%s", destdir, base_of(abs));
        if (exists(dest)) {
                ed_msg("ft: destination exists");
                free(dest);
                return 0;
        }
        if (rename(abs, dest)) {
                ed_msg("ft: move failed");
                free(dest);
                return 0;
        }
        ed_setfile(dest);
        ed_msg("ft: moved");
        free(dest);
        return 1;
}

static void ft_refile(void) {
        int sz     = max_path();
        char* abs  = (char*)malloc((size_t)sz);
        char* rel  = (char*)malloc((size_t)sz);
        char* in   = (char*)malloc((size_t)sz);
        char* root = (char*)malloc((size_t)sz);
        char* dest = (char*)malloc((size_t)sz * 2);

        if (!abs || !rel || !in || !root || !dest) {
                free(abs);
                free(rel);
                free(in);
                free(root);
                free(dest);
                return;
        }
        if (!cur_rel(abs, sz, rel, sz)) goto done;
        if (ed_modified()) {
                ed_msg("ft: save first (C-x C-s)");
                goto done;
        }
        if (!ed_prompt("refile into (dir under root): ", in, sz) || !in[0])
                goto done;
        if (strstr(in, "..")) {
                ed_msg("ft: '..' not allowed");
                goto done;
        }
        while (in[0] == '/') memmove(in, in + 1, strlen(in));
        root_dir(root, sz);
        snprintf(dest, (size_t)sz * 2, "%s/%s", root, in);
        move_to(abs, dest);

done:
        free(abs);
        free(rel);
        free(in);
        free(root);
        free(dest);
}

static void ft_archive(void) {
        int sz     = max_path();
        char* abs  = (char*)malloc((size_t)sz);
        char* rel  = (char*)malloc((size_t)sz);
        char* root = (char*)malloc((size_t)sz);
        char* sub  = (char*)malloc((size_t)sz);
        char* dest = (char*)malloc((size_t)sz * 2);

        if (!abs || !rel || !root || !sub || !dest) {
                free(abs);
                free(rel);
                free(root);
                free(sub);
                free(dest);
                return;
        }
        if (!cur_rel(abs, sz, rel, sz)) goto done;
        if (ed_modified()) {
                ed_msg("ft: save first (C-x C-s)");
                goto done;
        }
        if (!strncmp(rel, ".archive/", 9)) {
                ed_msg("ft: already archived");
                goto done;
        }
        root_dir(root, sz);
        dir_of(rel, sub, sz);
        if (sub[0])
                snprintf(dest, (size_t)sz * 2, "%s/.archive/%s", root, sub);
        else
                snprintf(dest, (size_t)sz * 2, "%s/.archive", root);
        move_to(abs, dest);

done:
        free(abs);
        free(rel);
        free(root);
        free(sub);
        free(dest);
}

void init(void) {
        ed_defun("ft-open", ft_open);
        ed_defun("ft-new", ft_new);
        ed_defun("ft-todo", ft_todo);
        ed_defun("ft-agenda", ft_agenda);
        ed_defun("ft-refile", ft_refile);
        ed_defun("ft-archive", ft_archive);
        ed_defun("ft-follow", ft_follow);
        ed_defun("ft-link", ft_link);
        ed_defun("ft-tag", ft_tag);
        ed_defun("ft-tags", ft_tags);
        ed_defun("ft-example", ft_example);
        ed_bind(CC('o'), ft_open);
        ed_bind(CC('w'), ft_new);
        ed_bind(CC('t'), ft_todo);
        ed_bind(CC('a'), ft_agenda);
        ed_bind(CC('m'), ft_refile);
        ed_bind(CC('x'), ft_archive);
        ed_bind(CC('f'), ft_follow);
        ed_bind(CC('l'), ft_link);
        ed_bind(CC('g'), ft_tag);
        ed_bind(CC('s'), ft_tags);
        ed_select_mode_set(AGENDA, 1);
        ed_bind_buf(AGENDA, C('m'), agenda_visit);
        ed_bind_buf(AGENDA, C('j'), agenda_visit);
        ed_select_mode_set(TAGS_BUF, 1);
        ed_bind_buf(TAGS_BUF, C('m'), agenda_visit);
        ed_bind_buf(TAGS_BUF, C('j'), agenda_visit);
        ed_idle(on_idle);
}