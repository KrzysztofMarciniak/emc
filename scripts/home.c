/* home.c - *homepage*: a menu of commands. up/down (or j/k, C-n/C-p) move
 * between entries, RET runs the highlighted one. M-x homepage comes back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "emc.h"

#define HOME "*homepage*"
#define MAXITEM 128

/* label NULL: a section title (in keys). cmd: command run by name;
 * fn: used when there is no command. */
typedef struct {
        const char *label, *keys, *cmd;
        void (*fn)(void);
} Item;

static void open_scratch(void) { ed_buf_switch("*scratch*"); }

static void open_commands(void) {
        ed_buf_switch("*Commands*");
        if (!ed_call("list-commands")) ed_msg("try M-x RET to list commands");
}

static void open_startup_log(void) {
        if (ed_buf_exists("*startup-log*"))
                ed_buf_switch("*startup-log*");
        else
                ed_msg("no *startup-log* buffer");
}

static void open_scripts(void) {
        char path[1024];
        const char* d   = getenv("EMC_DIR");
        const char* src = d && d[0] ? d : "/usr/local/share/emc";
        if (ed_path_expand(src, path, sizeof path) > 0)
                ed_find_file(path);
        else
                ed_find_file(src);
}

static void open_config(void) {
        char path[1024];
        if (ed_path_expand("~/.emc.c", path, sizeof path) > 0)
                ed_find_file(path);
        else
                ed_find_file("~/.emc.c");
}

static const Item items[] = {
    {NULL, "GET STARTED", NULL, NULL},
    {"Find file", "C-x C-f", "find-file", NULL},
    {"Switch buffer", "C-x b", "switch-to-buffer", NULL},
    {"Save buffer", "C-x C-s", "save-buffer", NULL},
    {"Run a command", "M-x", "execute-command", NULL},
    {"List all commands", "", NULL, open_commands},
    {"Evaluate C code", "M-:", "eval-expression", NULL},
    {"Evaluate current line", "C-x C-e", "eval-line", NULL},
    {"Load a C script", "C-x C-l", "load-script", NULL},
    {"Open shell", "M-x shell", "shell", NULL},

    {NULL, "CONFIG & SCRIPTS", NULL, NULL},
    {"Open user config (~/.emc.c)", "", NULL, open_config},
    {"Open emc scripts", "", NULL, open_scripts},
    {"Open *startup-log*", "", NULL, open_startup_log},
    {"Restart config", "", "restart-config", NULL},
    {"Restart config (safe)", "", "restart-config-safe", NULL},

    {NULL, "FILES & BUFFERS", NULL, NULL},
    {"List buffers", "C-x C-b", "list-buffers", NULL},
    {"Kill buffer", "C-x k", "kill-buffer", NULL},
    {"Open scratch buffer", "", NULL, open_scratch},
    {"Recover crashed files", "", "recover-files", NULL},

    {NULL, "WINDOWS & VIEW", NULL, NULL},
    {"Split horizontally", "C-x 2", "split-window-below", NULL},
    {"Split vertically", "C-x 3", "split-window-right", NULL},
    {"Other window", "C-x o", "other-window", NULL},
    {"Close window", "C-x 0", "delete-window", NULL},
    {"Keep only current window", "C-x 1", "delete-other-windows", NULL},
    {"Zoom window", "C-x z", "zoom-window", NULL},
    {"Center cursor", "C-x c", "center-cursor", NULL},
    {"Center text (80 cols)", "C-x t", "center-text", NULL},
    {"Center text width...", "", "center-text-width", NULL},
    {"Wrap long lines", "C-x w", "toggle-wrap", NULL},
    {"Cursor info", "C-x =", "what-cursor-position", NULL},

    {NULL, "SELECTION & EDITING", NULL, NULL},
    {"Set mark", "C-@", "set-mark", NULL},
    {"Mark whole buffer", "C-x h", "mark-whole-buffer", NULL},
    {"Cut region", "C-w", "kill-region", NULL},
    {"Copy region", "M-w", "copy-region", NULL},
    {"Yank", "C-y", "yank", NULL},
    {"Cancel selection", "C-g", "keyboard-quit", NULL},
    {"Search forward", "C-s", "search-forward", NULL},
    {"Undo", "C-/", "undo", NULL},
    {"Redo", "M-_", "redo", NULL},
    {"Format JSON", "", "json-format", NULL},

    {NULL, "CODE NAVIGATION (clangd)", NULL, NULL},
    {"Go to definition", "M-.", "lsp-definition", NULL},
    {"Jump back", "M-,", "lsp-back", NULL},
    {"Find references", "M-?", "lsp-references", NULL},
    {"Complete symbol", "M-/", "lsp-complete", NULL},
    {"Hover", "C-c h", "lsp-hover", NULL},
    {"Hover in window", "C-c H", "lsp-hover-win", NULL},
    {"Rename", "C-c r", "lsp-rename", NULL},
    {"Format", "C-c f", "lsp-format", NULL},
    {"Diagnostics list", "C-c d", "lsp-diagnostics", NULL},
    {"Next diagnostic", "C-c n", "lsp-next-diag", NULL},
    {"Previous diagnostic", "C-c p", "lsp-prev-diag", NULL},
    {"Parameter hints on/off", "", "lsp-hints", NULL},
    {"LSP start", "", "lsp-start", NULL},
    {"LSP stop", "", "lsp-stop", NULL},
    {"LSP restart", "", "lsp-restart", NULL},
    {"LSP status", "", "lsp-status", NULL},

    {NULL, "SHELL", NULL, NULL},
    {"Run a shell command", "M-!", "shell-command", NULL},
    {"Interactive shell buffer", "C-c s", "shell", NULL},

    {NULL, "FT (notes outline)", NULL, NULL},
    {"Open notes root", "C-c o", "ft-open", NULL},
    {"New node", "C-c w", "ft-new", NULL},
    {"Cycle TODO / DONE", "C-c t", "ft-todo", NULL},
    {"Agenda", "C-c a", "ft-agenda", NULL},
    {"Refile node", "C-c m", "ft-refile", NULL},
    {"Archive node", "C-c x", "ft-archive", NULL},
    {"Follow file: link", "C-c f", "ft-follow", NULL},
    {"Insert file: link", "C-c l", "ft-link", NULL},
    {"Add tags", "C-c g", "ft-tag", NULL},
    {"Search tags", "C-c s", "ft-tags", NULL},
    {"Seed Selenographia", "", "ft-example", NULL},
    {"Import Man Pages", "", "ft-import-man-pages", NULL},

    {NULL, "LLM (OpenRouter)", NULL, NULL},
    {"Ask LLM", "C-c q", "llm-ask", NULL},
    {"Complete at point", "C-c c", "llm-complete", NULL},
    {"Auto-complete on/off", "C-c l", "llm-auto", NULL},
    {"New chat (*llm*)", "", "llm-new", NULL},
    {"Stop LLM request", "", "llm-stop", NULL},

    {NULL, "HELP & SESSION", NULL, NULL},
    {"Quit / Detach", "C-x C-c", "save-buffers-kill-emacs", NULL},
    {"Kill daemon", "", "kill-daemon", NULL}};
#define NITEMS ((int)(sizeof items / sizeof items[0]))

static int item_row[MAXITEM]; /* line of each item, -1 for titles */

static int item_at(int y) {
        int i;
        for (i = 0; i < NITEMS; i++)
                if (item_row[i] == y) return i;
        return -1;
}

static void goto_row(int y) { ed_goto(y, 6); }

static void next_item(void) {
        int i, y = ed_y(), first = -1;
        for (i = 0; i < NITEMS; i++) {
                if (item_row[i] < 0) continue;
                if (first < 0) first = item_row[i];
                if (item_row[i] > y) {
                        goto_row(item_row[i]);
                        return;
                }
        }
        if (first >= 0) goto_row(first);
}

static void prev_item(void) {
        int i, y = ed_y(), best = -1, last = -1;
        for (i = 0; i < NITEMS; i++) {
                if (item_row[i] < 0) continue;
                last = item_row[i];
                if (item_row[i] < y) best = item_row[i];
        }
        goto_row(best >= 0 ? best : last);
}

static void run_item(void) {
        int i = item_at(ed_y());
        if (i < 0) return;
        if (items[i].cmd) {
                if (!ed_call(items[i].cmd)) ed_msg("no such command");
        } else if (items[i].fn) {
                items[i].fn();
        }
}

static void open_home(void) { ed_buf_switch(HOME); }

void init(void) {
        char cur[64], line[160];
        int i;

        static const char* welcome[] = {"Welcome Back!",
                                        "Hello, World!",
                                        "Look who's back!",
                                        "Greetings!",
                                        "Back again? Stockholm syndrome?",
                                        "Oh no, not you again!"};

        static const char* taglines[] = {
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
            "// TODO: write documentation",
            "// TODO: fix bugs",
            "// TODO: go outside",
            "clang-format -i *.c",
            "warning: incompatible pointer types.",
            "valgrind --leak-check=full --show-leak-kinds=all "
            "--track-origins=yes <bin>",
            "tip: emc --daemon starts background session; emc -n [file] runs "
            "standalone.",
            "tip: EMC_DIR overrides script dir; EMC_TCC sets dir with "
            "libtcc1.a (or TCCLIB=/dir).",
            "tip: atomic saves write temp+fsync+rename; autosaves go to "
            "~/.local/state/emc/recover.",
            "tip: crash dumps write modified buffers via write(); M-x "
            "recover-files opens <name>~recovered.",
            "tip: scripts are guarded/timed out (5s); 3 failures disable the "
            "script; emc --safe skips ~/.emc.c.",
            "tip: daemon supervisor restarts crashed editor (up to 3/min); "
            "output cap 8MB, insert cap 256MB."};

        if (NITEMS > MAXITEM) {
                ed_msg("home.c: NITEMS exceeds MAXITEM");
                return;
        }

        snprintf(cur, sizeof cur, "%s", ed_buf_cur());

        srand((unsigned int)time(NULL));
        ed_buf_set("*scratch*",
                   "/* *scratch*: not tied to a file.\n"
                   "   M-: eval a C snippet   C-x C-e eval current line */\n");
        ed_set_modified(0);

        ed_buf_switch(HOME);
        ed_clear();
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
            "    ");

        ed_insert(welcome[rand() % (sizeof welcome / sizeof welcome[0])]);
        ed_insert("\n\n    ");
        ed_insert(taglines[rand() % (sizeof taglines / sizeof taglines[0])]);
        ed_insert("\n");

        for (i = 0; i < NITEMS; i++) {
                if (!items[i].label) {
                        item_row[i] = -1;
                        snprintf(line, sizeof line,
                                 "\n    %s\n    ----------------------------\n",
                                 items[i].keys);
                } else {
                        item_row[i] = ed_y();
                        snprintf(line, sizeof line, "      %-28s %s\n",
                                 items[i].label, items[i].keys);
                }
                ed_insert(line);
        }

        ed_insert(
            "\n"
            "    DAEMON & CRASH RECOVERY\n"
            "    ----------------------------\n"
            "\n"
            "      emc --daemon          run headless session; multiple "
            "clients share state\n"
            "      emc -n [file]         force standalone mode without "
            "connecting to daemon\n"
            "      emc --safe            load core scripts only; skip "
            "~/.emc.c\n"
            "      C-\\                   emergency exit or detach from "
            "daemon\n"
            "      ~/.local/state/emc    autosaves and crash recovery dumps\n"
            "\n"
            "    C SCRIPTING\n"
            "    ----------------------------\n"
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
            "      M-x lists all commands.  C-\\ is the emergency exit.\n"
            "\n"
            "    +--------------------------------------------------+\n"
            "      Built with C89 and libtcc. Hackable by design.\n"
            "    +--------------------------------------------------+\n");

        ed_select_mode_set(HOME, 1);
        ed_bind_buf(HOME, C('n'), next_item);
        ed_bind_buf(HOME, C('p'), prev_item);
        ed_bind_buf(HOME, 'j', next_item);
        ed_bind_buf(HOME, 'k', prev_item);
        ed_bind_buf(HOME, C('m'), run_item);
        ed_bind_buf(HOME, C('j'), run_item);
        ed_defun("homepage", open_home);

        ed_center_text_set(80); /* this buffer only */
        ed_goto(0, 0);
        next_item();
        ed_set_modified(0);

        if (ed_argc() > 1) ed_buf_switch(cur);
}
