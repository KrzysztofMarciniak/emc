/* entrypoint.c - loaded by emc at startup. edit to change what gets loaded. */
#include "emc.h"

void init(void) {
        ed_prefix(C('x'), 1000);
        ed_prefix(C('c'), 2000);
        ed_msg(
            "C-x C-c quit | C-x C-f open | M-x command | M-: eval C | C-x b "
            "buffer | C-x 2/3 split | M-. definition");
        ed_load("movement.c");
        ed_load("edit.c");
        ed_load("kill.c");
        ed_load("info.c");
        ed_load("recover.c");
        ed_load("config.c");
        ed_load("undo.c");
        ed_load("search.c");
        ed_load("buffer.c");
        ed_load("window.c");
        ed_load("view.c");
        ed_load("file.c");
        ed_load("eval.c");
        if (ed_safe()) { /* no shell, no language server, no LLM, no filetypes,
                            no home screen */
                ed_msg(
                    "safe mode: core scripts only (see *startup-log* for load "
                    "errors)");
                return;
        }
        ed_load("shell.c");
        ed_load("lsp.c");
        ed_load("llm.c"); /* after lsp.c: its TAB hands over to lsp-tab */
        ed_load("ft.c");
        ed_load("ft-man.c");
        ed_load("ft-extra.c");
        ed_load("ft-example-extra.c");
        ed_load("project.c");
        ed_load("home.c");
}
