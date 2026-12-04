#include "emc.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void init(void)
{
    char cur[64];

    static const char *welcome[] = {
        "Welcome Back!",
        "Hello, World!\n",
        "Look who's back!",
        "Greetings!",
        "Back again? Stockholm syndrome?",
        "Oh no, not you again!"
    };

    static const char *taglines[] = {
        "emacs-like editor with C scripting!",
        "tcc #1",
        "less editor, more hacking.",
        "C89 on the outside, chaos on the inside.",
        "C!",
        "tiny, hackable, extensible.",
        "written in C, extended in C.",
        "keep calm and compile...",
        "did you forget to free(p)?",
        "if (!p)\n"
        "    no more memory!\n"
        "    return 1",
        "the only limit is your address space.",
        "git commit -m 'finally works 6'",
        "git commit -m 'finally works final v2'",
        "first run: sizeof. second run: malloc.",
        "void* p = malloc(strlen(text) + null_terminator);",
        "int main(int argc, char *argv[])",
        "// TODO: write documentation\n",
        "// TODO: fix bugs\n",
        "// TODO: go outside",
        "clang-format -i *.c",
        "warning: incompatible pointer types.",
        "valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes <bin>"
    };

    snprintf(cur, sizeof cur, "%s", ed_buf_cur());

    srand((unsigned int)time(NULL));

    ed_buf_switch("*scratch*");
    ed_insert(
        "/* *scratch*: not tied to a file.\n"
        "   M-: eval a C snippet   C-x C-e eval current line */\n"
    );
    ed_set_modified(0);

    ed_buf_switch("*homepage*");

    ed_insert(
"\n"
"             _           _   _          _\n"
"            /\\ \\        /\\_\\/\\_\\ _    /\\ \\\n"
"           /  \\ \\      / / / / //\\_\\ /  \\ \\\n"
"          / /\\ \\ \\    /\\ \\/ \\ \\/ / // /\\ \\ \\\n"
"         / / /\\ \\_\\  /  \\____\\__/ // / /\\ \\ \\\n"
"        / /_/_ \\/_/ / /\\/________// / /  \\ \\_\\\n"
"       / /____/\\   / / /\\/_// / // / /    \\/_/\n"
"      / /\\____\\/  / / /    / / // / /\n"
"     / / /______ / / /    / / // / /________\n"
"    / / /_______\\\\/_/    / / // / /_________\\\n"
"    \\/__________/        \\/_/ \\/____________/\n"
"\n"
"    "
    );

    ed_insert(welcome[rand() %
        (sizeof welcome / sizeof welcome[0])]);

    ed_insert("\n\n    ");

    ed_insert(taglines[rand() %
        (sizeof taglines / sizeof taglines[0])]);

    ed_insert(
"\n"
"\n"
"    +--------------------------------------------------+\n"
"\n"
"    GET STARTED\n"
"    -----------\n"
"\n"
"      C-x C-f    Find file\n"
"      C-x b      Switch buffer\n"
"      C-x C-s    Save buffer\n"
"      M-x        Run a command\n"
"      M-:        Evaluate C code\n"
"      C-x C-l    Load a C script\n"
"      M-x shell  Open shell\n"
"\n"
"    FILES & BUFFERS\n"
"    ---------------\n"
"\n"
"      C-x C-f    Open file or directory\n"
"      C-x C-b    List buffers\n"
"      C-x b      Switch buffer (RET = previous)\n"
"      C-x k      Kill buffer\n"
"\n"
"    WINDOWS\n"
"    -------\n"
"\n"
"      C-x 2      Split horizontally\n"
"      C-x 3      Split vertically\n"
"      C-x o      Other window\n"
"      C-x 0      Close window\n"
"      C-x 1      Keep only current window\n"
"      C-x z      Zoom window\n"
"      C-x c      Center mode\n"
"\n"
"    CODE NAVIGATION (clangd)\n"
"    ------------------------\n"
"\n"
"      M-.        Go to definition\n"
"      M-,        Jump back\n"
"      M-?        Find references\n"
"      M-/        Complete symbol\n"
"      C-c h      Hover\n"
"      C-c r      Rename\n"
"      C-c f      Format\n"
"      C-c d      Diagnostics\n"
"\n"
"    C SCRIPTING\n"
"    -----------\n"
"\n"
"      Evaluate a snippet directly:\n"
"\n"
"        M-:\n"
"        ed_msg(\"Hello, World!\");\n"
"\n"
"      Add a command on the fly:\n"
"\n"
"        static void say_hello(void)\n"
"        {\n"
"            ed_msg(\"hello\");\n"
"        }\n"
"\n"
"        void init(void)\n"
"        {\n"
"            ed_defun(\"say-hello\", say_hello);\n"
"        }\n"
"\n"
"      Save as test.c, then:\n"
"\n"
"        C-x C-l test.c RET\n"
"        M-x say-hello RET\n"
"\n"
"      Reload the script to replace its command.\n"
"      Put personal commands in ~/.emc.c.\n"
"\n"
"    SELECTION & EDITING\n"
"    -------------------\n"
"\n"
"      C-@        Set mark\n"
"      C-w        Cut region\n"
"      M-w        Copy region\n"
"      C-y        Yank\n"
"      C-g        Cancel selection\n"
"      C-s        Search\n"
"      TAB        Complete prompts\n"
"\n"
"    SHELL\n"
"    -----\n"
"\n"
"      M-!        Run a shell command\n"
"      M-x shell  Interactive shell buffer\n"
"      C-c s      Open shell\n"
"\n"
"    HELP\n"
"    ----\n"
"\n"
"      M-x        List available commands\n"
"      C-x C-l    Load more C scripts\n"
"      C-x C-c    Quit\n"
"      C-\\        Emergency exit\n"
"\n"
"    +--------------------------------------------------+\n"
"      Built with C89 and libtcc. Hackable by design.\n"
"    +--------------------------------------------------+\n"
    );

    ed_goto(0, 0);
    ed_set_modified(0);

    if (ed_argc() > 1)
        ed_buf_switch(cur);
}
