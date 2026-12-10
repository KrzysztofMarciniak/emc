/* eval.c - M-x named commands, M-: eval C, C-x C-e eval line, C-x C-l load */
#include <stdio.h>
#include <string.h>

#include "emc.h"

static void list_commands(void) {
        int i;
        ed_buf_switch("*Commands*");
        ed_clear();
        for (i = 0; i < ed_cmd_count(); i++) {
                ed_insert(ed_cmd_name(i));
                ed_insert("\n");
        }
        ed_set_modified(0);
        ed_goto(0, 0);
}

static void execute(void) {
        char b[64];
        if (!ed_prompt_c("M-x ", b, sizeof b, ed_gen_commands)) return;
        if (!b[0]) {
                list_commands();
                return;
        }
        if (!ed_call(b)) ed_msg("unknown command (M-x RET lists commands)");
}

static void eval(void) {
        char b[512];
        if (ed_prompt("eval C: ", b, sizeof b) && b[0]) ed_eval(b);
}

static void eval_line(void) { ed_eval(ed_line(ed_y())); }

static void load(void) {
        char b[256];
        if (ed_prompt_c("load script: ", b, sizeof b, ed_gen_files) && b[0])
                ed_load(b);
}

void init(void) {
        ed_bind(M('x'), execute);
        ed_bind(M(':'), eval);
        ed_bind(CX(C('e')), eval_line);
        ed_bind(CX(C('l')), load);
        ed_defun("execute-command", execute);
        ed_defun("eval-expression", eval);
        ed_defun("eval-line", eval_line);
        ed_defun("load-script", load);
}
