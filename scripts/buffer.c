/* buffer.c - switch, kill, list buffers.  C-x b  C-x k  C-x C-b */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emc.h"

static inline int ask_yes(const char* q) {
        char a[8];
        return ed_prompt(q, a, sizeof a) && (a[0] == 'y' || a[0] == 'Y');
}

static void switch_cmd(void) {
        char b[ed_get_max_buffer_length_name()];
        char pr[ed_get_max_buffer_length_name() + 32];
        const char* p = ed_buf_prev();

        snprintf(pr, sizeof pr,
                 "switch to buffer (default %s): ", p[0] ? p : "none");

        if (!ed_prompt_c(pr, b, sizeof b, ed_gen_buffers)) return;

        if (!b[0]) {
                if (!p[0]) return;
                snprintf(b, sizeof b, "%s", p);
        }

        ed_buf_switch(b);
}

static void kill_cmd(void) {
        char b[ed_get_max_buffer_length_name()];
        bool b_modified = false;

        if (!ed_prompt_c("kill buffer (default current): ", b, sizeof b,
                         ed_gen_buffers))
                return;
        if (!b[0]) snprintf(b, sizeof b, "%s", ed_buf_cur());
        if (!ed_buf_exists(b)) {
                ed_msg("no such buffer");
                return;
        }

        for (int i = 0; i < ed_buf_count(); i++) {
                if (!strcmp(ed_buf_name(i), b)) {
                        b_modified = ed_buf_modified(i);
                        break;
                }
        }
        if (b_modified && !ask_yes("buffer modified, kill anyway? (y/n): "))
                return;
        if (!ed_buf_kill(b)) ed_msg("cannot kill the last buffer");
}

static void list_cmd(void) {
        char cur[ed_get_max_buffer_length_name()];
        char line[ed_get_max_buffer_length_name() +
                  ed_get_max_filename_length() + 64];
        const char* name;
        bool current, modified;

        snprintf(cur, sizeof cur, "%s", ed_buf_cur());

        ed_buf_switch("*Buffer List*");
        ed_clear();

        ed_insert("  Buffer                   File\n");
        ed_insert("------------------------------------------------\n");

        for (int i = 0; i < ed_buf_count(); i++) {
                name     = ed_buf_name(i);
                current  = !strcmp(name, cur);
                modified = strcmp(name, "*buffer list*") && ed_buf_modified(i);

                snprintf(line, sizeof line, "%c %-22s %c %s\n",
                         current ? '>' : ' ', name, modified ? '*' : ' ',
                         ed_buf_file(i));

                ed_insert(line);
        }

        ed_set_modified(false);
        ed_goto(0, 0);
}

void init(void) {
        ed_bind(CX('b'), switch_cmd);
        ed_bind(CX('k'), kill_cmd);
        ed_bind(CX(C('b')), list_cmd);
        ed_defun("switch-to-buffer", switch_cmd);
        ed_defun("kill-buffer", kill_cmd);
        ed_defun("list-buffers", list_cmd);
}
