/* file.c - open (one buffer per file), save, quit. opens argv[1] at startup. */
#include <stdbool.h>
#include <stdio.h>

#include "emc.h"

static int any_modified(void) {
        int i;
        for (i = 0; i < ed_buf_count(); i++)
                if (ed_buf_modified(i)) return 1;
        return 0;
}

static void open_path(const char* in) { ed_find_file(in); }

static void save(void) {
        char p[ed_get_max_filename_length()];
        FILE* fp;
        int i;

        if (!*ed_file()) {
                if (!ed_prompt_c("write file: ", p, sizeof p, ed_gen_files) ||
                    !p[0])
                        return;
                ed_setfile(p);
        }
        fp = fopen(ed_file(), "wb");
        if (!fp) {
                ed_msg("cannot write file");
                return;
        }
        for (i = 0; i < ed_lines(); i++) {
                fputs(ed_line(i), fp);
                fputc('\n', fp);
        }
        fclose(fp);
        ed_set_modified(0);
        ed_msg("saved");
}

static void open_cmd(void) {
        char p[ed_get_max_filename_length()];
        if (ed_prompt_c("find file: ", p, sizeof p, ed_gen_files) && p[0])
                open_path(p);
}

static void kill_daemon(void) {
        char a[8];
        if (any_modified() &&
            (!ed_prompt("modified buffers exist, stop daemon? (y/n): ", a,
                        sizeof a) ||
             (a[0] != 'y' && a[0] != 'Y')))
                return;
        ed_kill();
}

static void quit(void) {
        char a[8];
        if (ed_daemon()) { /* the session lives on; this only detaches */
                ed_quit();
                return;
        }
        if (any_modified()) {
                if (!ed_prompt("modified buffers exist, quit? (y/n): ", a,
                               sizeof a) ||
                    (a[0] != 'y' && a[0] != 'Y'))
                        return;
        }
        ed_quit();
}

void init(void) {
        ed_bind(CX(C('s')), save);
        ed_bind(CX(C('f')), open_cmd);
        ed_bind(CX(C('c')), quit);
        ed_defun("save-buffer", save);
        ed_defun("find-file", open_cmd);
        ed_defun("save-buffers-kill-emacs", quit);
        ed_defun("kill-daemon", kill_daemon);
        if (ed_argc() > 1) open_path(ed_argv(1));
}
