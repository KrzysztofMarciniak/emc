/* buffer.c - switch, kill, list buffers.  C-x b  C-x k  C-x C-b */
#include "emc.h"
#include <stdio.h>
#include <string.h>

static int ask_yes(const char *q)
{
    char a[8];
    return ed_prompt(q, a, sizeof a) && a[0] == 'y';
}

static void switch_cmd(void)
{
    char b[64], pr[128];
    const char *p = ed_buf_prev();

    snprintf(pr, sizeof pr, "switch to buffer (default %s): ", p[0] ? p : "none");
    if (!ed_prompt_c(pr, b, sizeof b, ed_gen_buffers)) return;
    if (!b[0]) {
        if (!p[0]) return;
        snprintf(b, sizeof b, "%s", p);
    }
    ed_buf_switch(b);
}

static void kill_cmd(void)
{
    char b[64];
    int i, mod = 0;

    if (!ed_prompt_c("kill buffer (default current): ", b, sizeof b, ed_gen_buffers)) return;
    if (!b[0]) snprintf(b, sizeof b, "%s", ed_buf_cur());
    if (!ed_buf_exists(b)) { ed_msg("no such buffer"); return; }
    for (i = 0; i < ed_buf_count(); i++)
        if (!strcmp(ed_buf_name(i), b)) mod = ed_buf_modified(i);
    if (mod && !ask_yes("buffer modified, kill anyway? (y/n): ")) return;
    if (!ed_buf_kill(b)) ed_msg("cannot kill the last buffer");
}

static void list_cmd(void)
{
    char cur[64], line[512];
    int i;

    snprintf(cur, sizeof cur, "%s", ed_buf_cur());
    ed_buf_switch("*Buffer List*");
    ed_clear();
    ed_insert("CM  Buffer                 File\n");
    for (i = 0; i < ed_buf_count(); i++) {
        snprintf(line, sizeof line, "%c%c  %-22s %s\n",
                 strcmp(ed_buf_name(i), cur) ? ' ' : '.',
                 (strcmp(ed_buf_name(i), "*Buffer List*") && ed_buf_modified(i)) ? '*' : ' ',
                 ed_buf_name(i), ed_buf_file(i));
        ed_insert(line);
    }
    ed_set_modified(0);
    ed_goto(0, 0);
}

void init(void)
{
    ed_bind(CX('b'), switch_cmd);
    ed_bind(CX('k'), kill_cmd);
    ed_bind(CX(C('b')), list_cmd);
    ed_defun("switch-to-buffer", switch_cmd);
    ed_defun("kill-buffer", kill_cmd);
    ed_defun("list-buffers", list_cmd);
}
