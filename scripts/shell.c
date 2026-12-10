/* shell.c - M-x shell (a shell in the *shell* buffer), M-! (run one command).
 * the shell is a plain pipe, not a terminal: no curses programs, but cd,
 * pipes, builds and git work. RET runs the last line, TAB completes files,
 * C-c C-c interrupts. set EMC_SHELL to use another shell (default $SHELL).
 * both run as ed_proc children: the core reads their output and reaps them,
 * M-! no longer blocks the editor while the command runs. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emc.h"

#define SHBUF "*shell*"

static EdProc* sh; /* the shell, NULL when not running */
static int sh_gen; /* bumps on every start and kill: output of an old shell is
                      ignored */

static void clean(char* s, int* n) {
        int i, o = 0;
        for (i = 0; i < *n; i++) {
                unsigned char c = (unsigned char)s[i];
                if (c == 27) {
                        if (i + 1 < *n && s[i + 1] == '[') {
                                i += 2;
                                while (i < *n &&
                                       !(s[i] >= 0x40 && s[i] <= 0x7e))
                                        i++;
                        }
                        continue;
                }
                if (c == '\r' || c == 0) continue;
                s[o++] = (char)c;
        }
        s[o] = 0;
        *n   = o;
}

static void sh_data(EdProc* p, const char* b, int n) {
        char t[4097];
        if ((int)(long)ed_proc_user(p) != sh_gen) return;
        if (n > 4096) n = 4096;
        memcpy(t, b, (size_t)n);
        t[n] = 0;
        clean(t, &n);
        if (n) ed_buf_append(SHBUF, t);
}

static void sh_exit(EdProc* p, int status) {
        (void)status;
        if ((int)(long)ed_proc_user(p) != sh_gen)
                return; /* it was killed on purpose: already reported */
        sh = NULL;
        ed_buf_append(SHBUF, "\n[shell exited]\n");
}

static int shell_start(void) {
        const char *argv[20], *shn;
        char cmd[256], *t;
        EdProcOpts o;
        int n = 3;

        if (sh) return 1;
        shn = getenv("EMC_SHELL");
        if (!shn || !shn[0]) shn = getenv("SHELL");
        if (!shn || !shn[0]) shn = "/bin/sh";
        snprintf(cmd, sizeof cmd, "%s", shn);
        argv[0] = "env"; /* a pipe is not a terminal: say so, and no pager */
        argv[1] = "TERM=dumb";
        argv[2] = "PAGER=cat";
        for (t = strtok(cmd, " "); t && n < 19; t = strtok(NULL, " "))
                argv[n++] = t;
        argv[n] = NULL;
        memset(&o, 0, sizeof o);
        o.stdin_pipe   = 1;
        o.merge_stderr = 1;
        o.max_output   = -1; /* a shell session has no end */
        o.on_data      = sh_data;
        o.on_exit      = sh_exit;
        o.user         = (void*)(long)++sh_gen;
        sh             = ed_proc_start(argv, &o);
        if (!sh) {
                ed_msg("shell: cannot start");
                return 0;
        }
        return 1;
}

static void shell_cmd(void) {
        int fresh = !sh;
        ed_buf_switch(SHBUF);
        if (!shell_start()) return;
        if (fresh) ed_buf_append(SHBUF, "$ ");
        ed_goto(ed_lines() - 1, ed_line_len(ed_lines() - 1));
}

static void shell_ret(void) {
        char line[2048], send[2200];
        const char* l;
        int last = ed_lines() - 1;

        if (!sh) {
                ed_msg("shell not running (M-x shell)");
                return;
        }
        l = ed_line(last);
        if (!strncmp(l, "$ ", 2)) l += 2;
        snprintf(line, sizeof line, "%s", l);
        ed_goto(last, ed_line_len(last));
        ed_insert("\n");
        /* the printf makes the shell print the next prompt when the line is
         * done */
        snprintf(send, sizeof send, "%s\nprintf '$ '\n", line);
        if (!ed_proc_write(sh, send, (int)strlen(send)))
                ed_buf_append(SHBUF, "\n[shell died]\n");
}

static void interrupt(void) {
        if (sh) {
                kill(-ed_proc_pid(sh), SIGINT);
                ed_msg("interrupt sent");
        } /* its process group */
}

/* --- TAB: complete the last word of the line as a file name --- */
static char tc[64][256];
static int ntc;
static const char* tcp;

static void tc_add(const char* c) {
        if (ntc < 64 && !strncmp(c, tcp, strlen(tcp))) {
                snprintf(tc[ntc], sizeof tc[0], "%s", c);
                ntc++;
        }
}

static void shell_tab(void) {
        int y = ed_y(), x = ed_x(), i, j, l, s0;
        const char* ln = ed_line(y);
        char w[256];

        for (s0 = x; s0 > 0 && ln[s0 - 1] != ' '; s0--);
        if (x - s0 >= (int)sizeof w) return;
        memcpy(w, ln + s0, (size_t)(x - s0));
        w[x - s0] = 0;
        ntc       = 0;
        tcp       = w;
        ed_gen_files(w, tc_add);
        if (!ntc) {
                ed_msg("no match");
                return;
        }
        l = (int)strlen(tc[0]);
        for (i = 1; i < ntc; i++) {
                for (j = 0; j < l && tc[i][j] == tc[0][j]; j++);
                l = j;
        }
        if (l > (int)strlen(w)) {
                char add[256];
                snprintf(add, sizeof add, "%.*s", l - (int)strlen(w),
                         tc[0] + strlen(w));
                ed_insert(add);
        } else if (ntc > 1) {
                char m[512];
                int len = snprintf(m, sizeof m, "%d matches:", ntc);
                for (i = 0; i < ntc && len < 400; i++) {
                        const char* sl = strrchr(tc[i], '/');
                        len += snprintf(m + len, sizeof m - (size_t)len, " %s",
                                        sl ? sl + 1 : tc[i]);
                }
                ed_msg(m);
        }
}

/* --- M-! : run one command, show output --- */
typedef struct {
        EdSb* out;
} Cmd;

static void cmd_data(EdProc* p, const char* b, int n) {
        ed_sb_put(((Cmd*)ed_proc_user(p))->out, b, n);
}

static void cmd_exit(EdProc* p, int status) {
        Cmd* c    = (Cmd*)ed_proc_user(p);
        char* out = strdup(ed_sb_str(c->out));
        int n = ed_sb_len(c->out), nl = 0, i;

        (void)status;
        ed_sb_free(c->out);
        free(c);
        if (!n) {
                ed_msg("(no output)");
                free(out);
                return;
        }
        if (n >=
            (1 << 20)) { /* the core stopped the command at the output cap */
                ed_buf_set("*shell command*", out);
                ed_buf_append("*shell command*", "\n[output cut at 1 MB]\n");
                ed_show("*shell command*");
                free(out);
                return;
        }
        for (i = 0; i < n; i++)
                if (out[i] == '\n') nl++;
        if (nl <= 1 && n < 200) {
                if (out[n - 1] == '\n') out[n - 1] = 0;
                ed_msg(out);
        } else {
                ed_buf_set("*shell command*", out);
                ed_show("*shell command*");
        }
        free(out);
}

static void shell_command(void) {
        char c[512];
        const char* argv[4];
        EdProcOpts o;
        Cmd* run;

        if (!ed_prompt_c("shell command: ", c, sizeof c, ed_gen_files) || !c[0])
                return;
        run      = (Cmd*)malloc(sizeof *run);
        run->out = ed_sb_new();
        argv[0]  = "sh";
        argv[1]  = "-c";
        argv[2]  = c;
        argv[3]  = NULL;
        memset(&o, 0, sizeof o);
        o.merge_stderr = 1; /* what "2>&1" did; stdin is /dev/null now */
        o.max_output   = 1L << 20;
        o.on_data      = cmd_data;
        o.on_exit      = cmd_exit;
        o.user         = run;
        if (!ed_proc_start(argv, &o)) {
                ed_sb_free(run->out);
                free(run);
                ed_msg("cannot run");
                return;
        }
        ed_msg("running...");
}

static void shell_stop(void) {
        if (!sh) return;
        sh_gen++; /* its output and exit are not wanted any more */
        ed_proc_stop(sh);
        sh = NULL;
        ed_buf_append(SHBUF, "\n[shell killed]\n");
}

void init(void) {
        ed_defun("shell", shell_cmd);
        ed_defun("shell-command", shell_command);
        ed_defun("shell-kill", shell_stop);
        ed_bind(M('!'), shell_command);
        ed_bind_buf(SHBUF, C('m'), shell_ret);
        ed_bind_buf(SHBUF, C('j'), shell_ret);
        ed_bind_buf(SHBUF, C('i'), shell_tab);
        ed_bind_buf(SHBUF, CC(C('c')), interrupt);
        ed_bind(CC('s'), shell_cmd);
}
