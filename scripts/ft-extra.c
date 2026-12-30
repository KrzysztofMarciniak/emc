/* ft-extra.c - everyday extras for ft-mode. loaded after ft.c; replaces
 * ft-todo and ft-agenda.
 *
 *   C-c u  ft-due        set due: date (YYYY-MM-DD, today, tomorrow, +N)
 *   C-c i  ft-priority   set priority: A/B/C
 *   C-c e  ft-repeat     set repeat: daily/weekly/monthly/yearly or 3d 2w
 *   C-c k  ft-capture    one line -> TODO node in inbox/
 *   C-c j  ft-journal    today's journal/YYYY-MM-DD
 *   C-c /  ft-search     search all note text
 *   C-c b  ft-check      toggle [ ] / [x] on this line, update progress:
 *   C-c B  ft-backlinks  notes linking to this one
 *   C-c T  ft-template   new node from templates/
 */
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "emc.h"

#define AGENDA "*ft-agenda*"
#define SEARCH "*ft-search*"
#define BACK "*ft-backlinks*"
#define PSZ 4096
#define MAXHITS 2000

/* ---- paths ---- */

static void root_dir(char* out, int n) {
        const char *r = getenv("FT_ROOT"), *h = getenv("HOME");
        int l;
        if (r && *r)
                snprintf(out, n, "%s", r);
        else
                snprintf(out, n, "%s/notes", h ? h : ".");
        l = strlen(out);
        while (l > 1 && out[l - 1] == '/') out[--l] = 0;
}

static int is_dir(const char* p) {
        struct stat st;
        return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int exists(const char* p) {
        struct stat st;
        return stat(p, &st) == 0;
}

/* create every parent directory of path */
static void make_parents(const char* path) {
        char t[PSZ];
        char* p;
        snprintf(t, sizeof t, "%s", path);
        for (p = t + 1; *p; p++)
                if (*p == '/') {
                        *p = 0;
                        mkdir(t, 0777);
                        *p = '/';
                }
}

/* ---- dates ---- */

static void fmt_day(time_t t, char* out) {
        strftime(out, 11, "%Y-%m-%d", localtime(&t));
}

/* noon, so that adding days is safe across DST */
static time_t mk_day(int y, int m, int d) {
        struct tm tm;
        memset(&tm, 0, sizeof tm);
        tm.tm_year  = y - 1900;
        tm.tm_mon   = m - 1;
        tm.tm_mday  = d;
        tm.tm_hour  = 12;
        tm.tm_isdst = -1;
        return mktime(&tm);
}

static void day_from_today(int n, char* out) {
        time_t now   = time(NULL);
        struct tm tm = *localtime(&now);
        fmt_day(mk_day(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday + n), out);
}

static int parse_day(const char* s, int* y, int* m, int* d) {
        char back[11];
        if (strlen(s) != 10 || sscanf(s, "%d-%d-%d", y, m, d) != 3) return 0;
        fmt_day(mk_day(*y, *m, *d), back);
        return !strcmp(back, s); /* rejects 2027-02-30 */
}

/* "weekly", "3d", ... -> step and unit (d w m y) */
static int parse_repeat(const char* s, int* n, char* unit) {
        char u, extra;
        *n = 1;
        if (!strcmp(s, "daily"))
                *unit = 'd';
        else if (!strcmp(s, "weekly"))
                *unit = 'w';
        else if (!strcmp(s, "monthly"))
                *unit = 'm';
        else if (!strcmp(s, "yearly"))
                *unit = 'y';
        else if (sscanf(s, "%d%c%c", n, &u, &extra) == 2 && *n > 0 &&
                 *n < 1000 && strchr("dwmy", u))
                *unit = u;
        else
                return 0;
        return 1;
}

/* the first occurrence after both the old due date and today. counts from
 * the old date each time, so Jan 31 monthly gives Feb 28, then stops
 * drifting within that catch-up. */
static void next_due(const char* due, int n, char unit, char* out) {
        int y, m, d, k;
        char today[11];
        day_from_today(0, today);
        if (!parse_day(due, &y, &m, &d)) {
                sscanf(today, "%d-%d-%d", &y, &m, &d);
                due = today;
        }
        for (k = 1; k < 100000; k++) {
                if (unit == 'd' || unit == 'w') {
                        fmt_day(mk_day(y, m, d + k * n * (unit == 'w' ? 7 : 1)),
                                out);
                } else {
                        int months = (m - 1) + k * n * (unit == 'y' ? 12 : 1);
                        int ny = y + months / 12, nm = months % 12 + 1;
                        time_t last = mk_day(ny, nm + 1, 0);
                        int max     = localtime(&last)->tm_mday;
                        fmt_day(mk_day(ny, nm, d < max ? d : max), out);
                }
                if (strcmp(out, today) > 0 && strcmp(out, due) > 0) return;
        }
}

/* ---- header of the current buffer ---- */

static int header_end(void) {
        int i = 0;
        while (i < ed_lines() && ed_line(i)[0]) i++;
        return i;
}

static int is_node(void) {
        const char* l = ed_line(0);
        int i         = 0;
        while (isalpha((unsigned char)l[i])) i++;
        if (i && l[i] == ':') return 1;
        ed_msg("ft: not a node (no header)");
        return 0;
}

static int hdr_line(const char* key) {
        int i, h = header_end(), k = strlen(key);
        for (i = 0; i < h; i++)
                if (!strncmp(ed_line(i), key, k) && ed_line(i)[k] == ':')
                        return i;
        return -1;
}

static void hdr_get(const char* key, char* out, int n) {
        int i = hdr_line(key);
        const char* v;
        int l;
        out[0] = 0;
        if (i < 0) return;
        v = ed_line(i) + strlen(key) + 1;
        while (*v == ' ') v++;
        snprintf(out, n, "%s", v);
        l = strlen(out);
        while (l && out[l - 1] == ' ') out[--l] = 0;
}

static void hdr_set(const char* key, const char* val) {
        char line[256];
        int i = hdr_line(key), h = header_end(), y = ed_y(), x = ed_x();
        snprintf(line, sizeof line, "%s:%s%s", key, *val ? " " : "", val);
        if (i >= 0) {
                ed_replace(i, 0, i, ed_line_len(i), line);
        } else if (h < ed_lines()) {
                strcat(line, "\n");
                ed_replace(h, 0, h, 0, line);
                if (y >= h) y++;
        } else {
                ed_goto(h - 1, ed_line_len(h - 1));
                ed_insert("\n");
                ed_insert(line);
        }
        ed_goto(y, x);
}

/* ---- due / priority / repeat / todo / checkbox ---- */

static void ft_due(void) {
        char in[32], day[11];
        int y, m, d, n;
        if (!is_node()) return;
        if (!ed_prompt("due (YYYY-MM-DD, today, tomorrow, +N; empty clears): ",
                       in, sizeof in))
                return;
        if (!in[0]) {
                hdr_set("due", "");
                return;
        }
        if (!strcmp(in, "today"))
                day_from_today(0, day);
        else if (!strcmp(in, "tomorrow"))
                day_from_today(1, day);
        else if (in[0] == '+' && sscanf(in + 1, "%d", &n) == 1)
                day_from_today(n, day);
        else if (parse_day(in, &y, &m, &d))
                snprintf(day, sizeof day, "%s", in);
        else {
                ed_msg("ft: bad date");
                return;
        }
        hdr_set("due", day);
}

static void ft_priority(void) {
        char in[8];
        if (!is_node()) return;
        if (!ed_prompt("priority (A/B/C; empty clears): ", in, sizeof in))
                return;
        in[0] = toupper((unsigned char)in[0]);
        if (in[0] && (in[1] || !strchr("ABC", in[0]))) {
                ed_msg("ft: priority is A, B or C");
                return;
        }
        hdr_set("priority", in);
}

static void ft_repeat(void) {
        char in[16], unit;
        int n;
        if (!is_node()) return;
        if (!ed_prompt("repeat (daily weekly monthly yearly 3d 2w; empty "
                       "clears): ",
                       in, sizeof in))
                return;
        if (in[0] && !parse_repeat(in, &n, &unit)) {
                ed_msg("ft: bad repeat");
                return;
        }
        hdr_set("repeat", in);
}

static void ft_todo(void) {
        char st[32], rep[32], due[32], next[11], msg[80], unit;
        int n;
        if (!is_node()) return;
        hdr_get("state", st, sizeof st);
        hdr_get("repeat", rep, sizeof rep);
        if (!strcmp(st, "TODO") && parse_repeat(rep, &n, &unit)) {
                hdr_get("due", due, sizeof due);
                next_due(due, n, unit, next);
                hdr_set("due", next);
                snprintf(msg, sizeof msg, "ft: done, next due %s (unsaved)",
                         next);
                ed_msg(msg);
                return;
        }
        hdr_set("state", !strcmp(st, "TODO")   ? "DONE"
                         : !strcmp(st, "DONE") ? ""
                                               : "TODO");
        ed_msg("ft: state changed (unsaved)");
}

/* offset of "[ ]" / "[x]" at the start of a list item or line, else -1 */
static int box_at(const char* l) {
        int i = 0;
        while (l[i] == ' ' || l[i] == '\t') i++;
        if ((l[i] == '-' || l[i] == '*' || l[i] == '+') && l[i + 1] == ' ')
                i += 2;
        if (l[i] == '[' && l[i + 1] && strchr(" xX", l[i + 1]) &&
            l[i + 2] == ']')
                return i;
        return -1;
}

static void ft_check(void) {
        int y = ed_y(), x = ed_x(), h, i, b, done = 0, all = 0;
        const char* l;
        char msg[64];
        if (!is_node()) return;
        h = header_end();
        if (y <= h) {
                ed_msg("ft: move to a line in the body");
                return;
        }
        l = ed_line(y);
        b = box_at(l);
        if (b >= 0) {
                ed_replace(y, b + 1, y, b + 2, l[b + 1] == ' ' ? "x" : " ");
        } else {
                i = 0;
                while (l[i] == ' ' || l[i] == '\t') i++;
                if (l[i] == '-' && l[i + 1] == ' ') {
                        ed_replace(y, i + 2, y, i + 2, "[ ] ");
                        x += 4;
                } else {
                        ed_replace(y, i, y, i, "- [ ] ");
                        x += 6;
                }
        }
        ed_goto(y, x);
        for (i = h + 1; i < ed_lines(); i++) {
                l = ed_line(i);
                b = box_at(l);
                if (b < 0) continue;
                all++;
                if (l[b + 1] != ' ') done++;
        }
        snprintf(msg, sizeof msg, "%d/%d", done, all);
        hdr_set("progress", msg);
        snprintf(msg, sizeof msg, "ft: %d/%d done", done, all);
        ed_msg(msg);
}

/* ---- walking the notes ---- */

typedef void (*Visit)(const char* path, void* arg);

/* every file under dir; hidden entries (.archive, .git) are skipped */
static void walk(const char* dir, Visit fn, void* arg, int depth) {
        DIR* d = opendir(dir);
        struct dirent* e;
        char path[PSZ];
        struct stat st;
        if (!d) return;
        while ((e = readdir(d)) != NULL) {
                if (e->d_name[0] == '.') continue;
                snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
                if (lstat(path, &st)) continue;
                if (S_ISDIR(st.st_mode)) {
                        if (depth < 32) walk(path, fn, arg, depth + 1);
                } else if (S_ISREG(st.st_mode)) {
                        fn(path, arg);
                }
        }
        closedir(d);
}

/* ---- agenda ---- */

typedef struct {
        char path[PSZ], title[200], due[11], prio;
        int bucket;
} Task;

typedef struct {
        const char* state;
        Task* v;
        int n, cap, skip; /* skip: length of "<root>/" */
        char today[11], week[11];
} Tasks;

static void collect_task(const char* path, void* arg) {
        Tasks* ts = arg;
        FILE* fp;
        char line[512], st[32] = "";
        Task t;
        int y, m, d;
        if (!strncmp(path + ts->skip, "templates/", 10)) return;
        fp = fopen(path, "rb");
        if (!fp) return;
        memset(&t, 0, sizeof t);
        t.prio = 'Z';
        while (fgets(line, sizeof line, fp)) {
                char *v, *e;
                line[strcspn(line, "\r\n")] = 0;
                if (!line[0]) break;
                v = strchr(line, ':');
                if (!v) continue;
                *v++ = 0;
                while (*v == ' ') v++;
                e = v + strlen(v);
                while (e > v && e[-1] == ' ') *--e = 0;
                if (!strcmp(line, "title"))
                        snprintf(t.title, sizeof t.title, "%s", v);
                else if (!strcmp(line, "state"))
                        snprintf(st, sizeof st, "%s", v);
                else if (!strcmp(line, "due") && parse_day(v, &y, &m, &d))
                        snprintf(t.due, sizeof t.due, "%s", v);
                else if (!strcmp(line, "priority") && *v && strchr("ABC", *v))
                        t.prio = *v;
        }
        fclose(fp);
        if (strcmp(st, ts->state)) return;
        snprintf(t.path, sizeof t.path, "%s", path);
        t.bucket = !t.due[0]                      ? 4
                   : strcmp(t.due, ts->today) < 0 ? 0
                   : !strcmp(t.due, ts->today)    ? 1
                   : strcmp(t.due, ts->week) <= 0 ? 2
                                                  : 3;
        if (ts->n == ts->cap) {
                int cap = ts->cap ? ts->cap * 2 : 64;
                Task* v = realloc(ts->v, cap * sizeof *v);
                if (!v) return;
                ts->v   = v;
                ts->cap = cap;
        }
        ts->v[ts->n++] = t;
}

static int cmp_task(const void* a, const void* b) {
        const Task *x = a, *y = b;
        int c;
        if (x->bucket != y->bucket) return x->bucket - y->bucket;
        if (x->prio != y->prio) return x->prio - y->prio;
        c = strcmp(x->due, y->due);
        return c ? c : strcmp(x->path, y->path);
}

static void load_tasks(Tasks* ts, const char* state) {
        char root[PSZ];
        root_dir(root, sizeof root);
        memset(ts, 0, sizeof *ts);
        ts->state = state;
        ts->skip  = strlen(root) + 1;
        day_from_today(0, ts->today);
        day_from_today(7, ts->week);
        walk(root, collect_task, ts, 0);
        if (ts->n) qsort(ts->v, ts->n, sizeof *ts->v, cmp_task);
}

static const char* buckets[] = {"OVERDUE", "TODAY", "NEXT 7 DAYS", "LATER",
                                "NO DATE"};

static void ft_agenda(void) {
        char st[64], line[PSZ + 300];
        Tasks ts;
        EdSb* sb;
        int i, last = -1;
        if (!ed_prompt("state (empty = TODO): ", st, sizeof st)) return;
        load_tasks(&ts, st[0] ? st : "TODO");
        if (!ts.n) {
                ed_msg("ft: nothing found");
                free(ts.v);
                return;
        }
        sb = ed_sb_new();
        for (i = 0; i < ts.n; i++) {
                Task* t = &ts.v[i];
                if (t->bucket != last) {
                        last = t->bucket;
                        ed_sb_s(sb, buckets[last]);
                        ed_sb_s(sb, "\n");
                }
                snprintf(line, sizeof line, "%s:1: %s%s%s%s%s\n", t->path,
                         t->prio == 'Z'   ? ""
                         : t->prio == 'A' ? "[A] "
                         : t->prio == 'B' ? "[B] "
                                          : "[C] ",
                         t->title, t->due[0] ? " (" : "", t->due,
                         t->due[0] ? ")" : "");
                ed_sb_s(sb, line);
        }
        ed_buf_set(AGENDA, ed_sb_str(sb));
        ed_sb_free(sb);
        free(ts.v);
        if (strcmp(ed_buf_cur(), AGENDA)) ed_show(AGENDA);
}

/* inserts today's and overdue tasks at the cursor (used by home.c) */
static void ft_home_summary(void) {
        Tasks ts;
        char line[300];
        int i, n = 0, shown = 0;
        load_tasks(&ts, "TODO");
        for (i = 0; i < ts.n; i++)
                if (ts.v[i].bucket <= 1) n++;
        if (n) {
                ed_insert("\n  DUE (C-c a for the agenda)\n");
                for (i = 0; i < ts.n && shown < 8; i++) {
                        Task* t = &ts.v[i];
                        if (t->bucket > 1) continue;
                        snprintf(line, sizeof line, "      %-8s %s\n",
                                 t->bucket ? "today" : "overdue", t->title);
                        ed_insert(line);
                        shown++;
                }
                if (n > shown) {
                        snprintf(line, sizeof line, "      +%d more\n",
                                 n - shown);
                        ed_insert(line);
                }
        }
        free(ts.v);
}

/* ---- capture / journal / templates ---- */

static const char* meeting_tpl =
    "title: {{title}}\nstate:\ntags: meeting\n\nDate: {{date}}\n"
    "Attendees:\n\nNotes:\n\nActions:\n- [ ] \n";
static const char* shopping_tpl =
    "title: {{title}}\nstate: TODO\ntags: shopping\n\n- [ ] \n";
static const char* project_tpl =
    "title: {{title}}\nstate: TODO\ntags: project\ndue:\npriority:\n\n"
    "Goal:\n\nSteps:\n- [ ] \n";

/* write text to a new file, filling in {{title}} and {{date}} */
static int write_new(const char* path, const char* text, const char* title) {
        FILE* fp;
        char today[11];
        if (exists(path)) return 0;
        make_parents(path);
        fp = fopen(path, "wb");
        if (!fp) return 0;
        day_from_today(0, today);
        while (*text) {
                if (!strncmp(text, "{{title}}", 9)) {
                        fputs(title, fp);
                        text += 9;
                } else if (!strncmp(text, "{{date}}", 8)) {
                        fputs(today, fp);
                        text += 8;
                } else {
                        fputc(*text++, fp);
                }
        }
        return fclose(fp) == 0;
}

static char* read_all(const char* path) {
        FILE* fp = fopen(path, "rb");
        char* s;
        size_t n;
        if (!fp) return NULL;
        s = malloc(65536);
        if (s) {
                n    = fread(s, 1, 65535, fp);
                s[n] = 0;
        }
        fclose(fp);
        return s;
}

static void open_end(const char* path) {
        ed_find_file(path);
        ed_goto(ed_lines() - 1, ed_line_len(ed_lines() - 1));
}

static void ft_capture(void) {
        char in[512], root[PSZ], path[PSZ + 64], stamp[32], text[640];
        time_t now = time(NULL);
        FILE* fp;
        int i;
        if (!ed_prompt("capture: ", in, sizeof in) || !in[0]) return;
        root_dir(root, sizeof root);
        strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", localtime(&now));
        snprintf(path, sizeof path, "%s/inbox/%s", root, stamp);
        for (i = 2; exists(path) && i < 1000; i++)
                snprintf(path, sizeof path, "%s/inbox/%s-%d", root, stamp, i);
        if (exists(path)) return;
        make_parents(path);
        fp = fopen(path, "wb");
        if (fp) {
                snprintf(text, sizeof text, "title: %s\nstate: TODO\ntags:\n\n",
                         in);
                fputs(text, fp);
        }
        if (!fp || fclose(fp))
                ed_msg("ft: capture failed");
        else
                ed_msg("ft: captured to inbox/");
}

static void ft_journal(void) {
        char root[PSZ], path[PSZ + 64], tpl[PSZ + 64], today[11];
        char* t;
        root_dir(root, sizeof root);
        day_from_today(0, today);
        snprintf(path, sizeof path, "%s/journal/%s", root, today);
        if (!exists(path)) {
                snprintf(tpl, sizeof tpl, "%s/templates/journal", root);
                t = read_all(tpl);
                if (!write_new(path,
                               t ? t
                                 : "title: {{date}}\nstate:\ntags: "
                                   "journal\n\n",
                               today)) {
                        ed_msg("ft: cannot create journal note");
                        free(t);
                        return;
                }
                free(t);
        }
        open_end(path);
}

static void gen_templates(const char* text, void (*add)(const char*)) {
        char root[PSZ], dir[PSZ + 16];
        DIR* d;
        struct dirent* e;
        (void)text;
        root_dir(root, sizeof root);
        snprintf(dir, sizeof dir, "%s/templates", root);
        d = opendir(dir);
        if (!d) return;
        while ((e = readdir(d)) != NULL)
                if (e->d_name[0] != '.') add(e->d_name);
        closedir(d);
}

/* write a template verbatim, keeping its {{placeholders}} */
static void seed(const char* root, const char* name, const char* text) {
        char path[PSZ + 64];
        FILE* fp;
        snprintf(path, sizeof path, "%s/templates/%s", root, name);
        make_parents(path);
        fp = fopen(path, "wb");
        if (!fp) return;
        fputs(text, fp);
        fclose(fp);
}

static void ft_template(void) {
        char root[PSZ], path[PSZ + 600], name[128], node[512];
        const char* base;
        char* t;
        root_dir(root, sizeof root);
        snprintf(path, sizeof path, "%s/templates", root);
        if (!is_dir(path)) { /* first use: seed the defaults */
                seed(root, "meeting", meeting_tpl);
                seed(root, "shopping", shopping_tpl);
                seed(root, "project", project_tpl);
        }
        if (!ed_prompt_c("template (TAB lists): ", name, sizeof name,
                         gen_templates) ||
            !name[0] || strchr(name, '/'))
                return;
        snprintf(path, sizeof path, "%s/templates/%s", root, name);
        t = read_all(path);
        if (!t) {
                ed_msg("ft: no such template");
                return;
        }
        if (ed_prompt("new node (a/b/name): ", node, sizeof node) && node[0]) {
                if (node[0] == '/' || node[strlen(node) - 1] == '/' ||
                    strstr(node, "..")) {
                        ed_msg("ft: bad node name");
                } else {
                        base = strrchr(node, '/');
                        base = base ? base + 1 : node;
                        snprintf(path, sizeof path, "%s/%s", root, node);
                        if (write_new(path, t, base))
                                open_end(path);
                        else
                                ed_msg("ft: node exists or cannot be created");
                }
        }
        free(t);
}

/* ---- search / backlinks (run on a worker thread) ---- */

typedef struct {
        char root[PSZ], want[PSZ]; /* want: text, or real path of the note */
        int backlinks, hits;
        char* out;
        size_t len, cap;
} Scan;

static void add_hit(Scan* s, const char* path, int no, const char* text) {
        char e[PSZ + 300];
        size_t n;
        snprintf(e, sizeof e, "%s:%d: %.200s\n", path, no, text);
        n = strlen(e);
        if (s->len + n + 1 > s->cap) {
                size_t cap = (s->len + n + 1) * 2;
                char* o    = realloc(s->out, cap);
                if (!o) return;
                s->out = o;
                s->cap = cap;
        }
        memcpy(s->out + s->len, e, n + 1);
        s->len += n;
        s->hits++;
}

static int contains_ci(const char* h, const char* needle) {
        size_t i, n = strlen(needle);
        for (; *h; h++) {
                for (i = 0; i < n; i++)
                        if (tolower((unsigned char)h[i]) !=
                            tolower((unsigned char)needle[i]))
                                break;
                if (i == n) return 1;
        }
        return 0;
}

static int links_to(const Scan* s, const char* path, const char* line) {
        const char* p = line;
        while ((p = strstr(p, "file:")) != NULL) {
                char target[1024], full[PSZ * 2], real[PSZ];
                size_t n;
                p += 5;
                n = strcspn(p, " \t)]>\"'\r\n");
                if (!n || n >= sizeof target) continue;
                memcpy(target, p, n);
                target[n] = 0;
                if (!strncmp(target, "./", 2))
                        snprintf(full, sizeof full, "%.*s/%s",
                                 (int)(strrchr(path, '/') - path), path,
                                 target + 2);
                else
                        snprintf(full, sizeof full, "%s/%s", s->root, target);
                if (is_dir(full)) strcat(full, "/index");
                if (realpath(full, real) && !strcmp(real, s->want)) return 1;
        }
        return 0;
}

static void scan_file(const char* path, void* arg) {
        Scan* s  = arg;
        FILE* fp = fopen(path, "rb");
        char line[2048];
        int no = 0;
        if (!fp) return;
        while (s->hits < MAXHITS && fgets(line, sizeof line, fp)) {
                no++;
                line[strcspn(line, "\r\n")] = 0;
                if (s->backlinks ? links_to(s, path, line)
                                 : contains_ci(line, s->want))
                        add_hit(s, path, no, line);
        }
        fclose(fp);
}

static void scan_work(void* arg) {
        Scan* s = arg;
        walk(s->root, scan_file, s, 0);
}

static void scan_done(void* arg) {
        Scan* s         = arg;
        const char* buf = s->backlinks ? BACK : SEARCH;
        if (s->hits) {
                ed_buf_set(buf, s->out);
                ed_show(buf);
                ed_msg(s->hits >= MAXHITS ? "ft: first 2000 matches"
                                          : "ft: RET jumps to the line");
        } else {
                ed_msg("ft: nothing found");
        }
        free(s->out);
        free(s);
}

static void start_scan(int backlinks, const char* want) {
        Scan* s = calloc(1, sizeof *s);
        if (!s) return;
        s->backlinks = backlinks;
        root_dir(s->root, sizeof s->root);
        snprintf(s->want, sizeof s->want, "%s", want);
        if (!ed_thread(scan_work, s, scan_done)) {
                ed_msg("ft: cannot start search");
                free(s);
        }
}

static void ft_search(void) {
        char in[256];
        if (ed_prompt("search notes: ", in, sizeof in) && in[0])
                start_scan(0, in);
}

static void ft_backlinks(void) {
        char real[PSZ];
        if (!ed_file()[0] || !realpath(ed_file(), real)) {
                ed_msg("ft: buffer has no file on disk");
                return;
        }
        start_scan(1, real);
}

/* RET on a "path:line: ..." result */
static void visit_hit(void) {
        char l[PSZ + 300];
        char* c;
        int no;
        snprintf(l, sizeof l, "%s", ed_line(ed_y()));
        c = strchr(l, ':');
        if (!c) return;
        *c = 0;
        no = atoi(c + 1);
        ed_find_file(l);
        ed_goto(no - 1, 0);
        ed_recenter();
}

static void result_buffer(const char* name) {
        ed_select_mode_set(name, 1);
        ed_bind_buf(name, C('m'), visit_hit);
        ed_bind_buf(name, C('j'), visit_hit);
}

#define CMD(key, name, fn) (ed_defun(name, fn), ed_bind(CC(key), fn))

void init(void) {
        CMD('t', "ft-todo", ft_todo);
        CMD('a', "ft-agenda", ft_agenda);
        CMD('u', "ft-due", ft_due);
        CMD('i', "ft-priority", ft_priority);
        CMD('e', "ft-repeat", ft_repeat);
        CMD('k', "ft-capture", ft_capture);
        CMD('j', "ft-journal", ft_journal);
        CMD('/', "ft-search", ft_search);
        CMD('b', "ft-check", ft_check);
        CMD('B', "ft-backlinks", ft_backlinks);
        CMD('T', "ft-template", ft_template);
        ed_defun("ft-home-summary", ft_home_summary);
        result_buffer(SEARCH);
        result_buffer(BACK);
}
