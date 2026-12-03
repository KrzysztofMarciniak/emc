/* home.c - *homepage* and *scratch* buffers. homepage is shown when no file given. */
#include "emc.h"
#include <string.h>
#include <stdio.h>

void init(void)
{
    char cur[64];

    snprintf(cur, sizeof cur, "%s", ed_buf_cur());

    ed_buf_switch("*scratch*");
    ed_insert("/* *scratch*: not tied to a file.\n"
              "   M-: eval a C snippet   C-x C-e eval the current line */\n");
    ed_set_modified(0);

    ed_buf_switch("*homepage*");
    ed_insert(
"emc - tiny emacs-like editor, scripted in C (libtcc JIT)\n"
"\n"
"  C-x C-f  open file          C-x C-s  save     TAB completes in prompts\n"
"  C-x b    switch buffer      C-x k    kill buffer     C-x C-b  list buffers\n"
"  M-x      run named command (RET alone lists them)\n"
"  M-:      eval a C snippet   C-x C-e  eval current line as C\n"
"  C-x C-l  load a script file (its init() runs)\n"
"  C-x 2/3  split stacked / side by side   C-x o  other window   C-x 0/1  close\n"
"  C-@ / shift+arrows  select    C-x z  zoom window    C-x c  center mode\n"
"  open a directory with C-x C-f: buffer of filenames, RET opens one\n"
"  M-x shell  shell buffer     M-!      run a shell command\n"
"  M-. M-, M-? M-/  clangd: definition, back, references, complete (C-c h r f d)\n"
"  C-x C-c  quit               C-\\      emergency exit\n"
"\n"
"use internal functions: M-:\n"
"    ed_msg('Hello, World!')\n"
"\n"
"add a command on the fly: save this as test.c\n"
"\n"
"    static void say_hello(void) { ed_msg(\"hello\"); }\n"
"    void init(void) { ed_defun(\"say-hello\", say_hello); }\n"
"\n"
"then: C-x C-l test.c RET, then M-x say-hello RET\n");
    ed_goto(0, 0);
    ed_set_modified(0);

    if (ed_argc() > 1) ed_buf_switch(cur);
}
