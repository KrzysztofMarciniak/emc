/* ft-example-extra.c - M-x ft-example-extra: a demo outline under
 * root/demo/ for the ft-extra features. dates are relative to today.
 * existing files are never overwritten. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "emc.h"

typedef struct {
        const char* name;
        const char* title;
        const char* state;
        int days;          /* due, from today; NODUE = none */
        const char* extra; /* more header lines */
        const char* body;
} Demo;

#define NODUE 9999

static const Demo demos[] = {
    {"index", "Demo: start here", "", NODUE, "",
     "Press C-c f on a link to open it.\n\n"
     "C-c a   agenda (RET at the prompt = TODO)\n"
     "C-c t   on file:demo/repeating moves its due date\n"
     "C-c b   on a line of file:demo/checklist toggles it\n"
     "C-c u   set due date      C-c i  priority    C-c e  repeat\n"
     "C-c /   search for: telescope\n"
     "C-c B   here: who links to this note\n"
     "C-c k   capture a line into inbox/\n"
     "C-c j   today's journal\n"
     "C-c T   new note from a template (TAB lists)\n"
     "M-x homepage  lists overdue and today's tasks\n\n"
     "Save changes with C-x C-s. Agenda and search read saved files.\n"},
    {"overdue", "Return library book", "TODO", -3, "priority: B\n",
     "An atlas of the Moon.\nBack to file:demo/index\n"},
    {"today", "Pay the electricity bill", "TODO", 0, "priority: A\n",
     "Back to file:demo/index\n"},
    {"repeating", "Water the plants", "TODO", 0, "repeat: weekly\n",
     "C-c t here: stays TODO, due: moves one week.\n"},
    {"checklist", "Pack for the trip", "TODO", 4, "progress: 1/3\n",
     "- [x] passport\n- [ ] charger\n- [ ] telescope\n"},
    {"later", "Renew passport", "TODO", 30, "priority: C\n",
     "Shows under LATER.\n"},
    {"someday", "Learn to sketch", "TODO", NODUE, "", "Shows under NO DATE.\n"},
    {"done", "Book the hotel", "DONE", -1, "",
     "Type DONE at the C-c a prompt to see this.\n"},
};

static void ft_example_extra(void) {
        const char *r = getenv("FT_ROOT"), *h = getenv("HOME");
        char root[4096], path[4200], due[16];
        int i, bad = 0;

        if (r && *r)
                snprintf(root, sizeof root, "%s", r);
        else
                snprintf(root, sizeof root, "%s/notes", h ? h : ".");
        mkdir(root, 0777);
        snprintf(path, sizeof path, "%s/demo", root);
        mkdir(path, 0777);

        for (i = 0; i < (int)(sizeof demos / sizeof demos[0]); i++) {
                const Demo* d = &demos[i];
                FILE* fp;
                snprintf(path, sizeof path, "%s/demo/%s", root, d->name);
                if (!access(path, F_OK)) continue;
                fp = fopen(path, "wb");
                if (!fp) {
                        bad = 1;
                        continue;
                }
                fprintf(fp, "title: %s\nstate:%s%s\ntags: demo\n", d->title,
                        *d->state ? " " : "", d->state);
                if (d->days != NODUE) {
                        time_t now   = time(NULL);
                        struct tm tm = *localtime(&now);
                        tm.tm_mday += d->days;
                        tm.tm_hour  = 12;
                        tm.tm_isdst = -1;
                        mktime(&tm);
                        strftime(due, sizeof due, "%Y-%m-%d", &tm);
                        fprintf(fp, "due: %s\n", due);
                }
                fprintf(fp, "%s\n%s", d->extra, d->body);
                if (fclose(fp)) bad = 1;
        }

        snprintf(path, sizeof path, "%s/demo/index", root);
        ed_find_file(path);
        ed_msg(bad ? "ft-example-extra: some notes could not be created"
                   : "ft-example-extra: ready");
}

void init(void) { ed_defun("ft-example-extra", ft_example_extra); }
