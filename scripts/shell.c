/* shell.c - M-x shell (a shell in the *shell* buffer), M-! (run one command).
 * the shell is a plain pipe, not a terminal: no curses programs, but cd,
 * pipes, builds and git work. RET runs the last line, TAB completes files,
 * C-c C-c interrupts. set EMC_SHELL to use another shell (default $SHELL). */
#include "emc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>

#define SHBUF "*shell*"

static int spid, rfd = -1, wfd = -1;

static void clean(char *s, int *n)
{
    int i, o = 0;
    for (i = 0; i < *n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == 27) {
            if (i + 1 < *n && s[i + 1] == '[') {
                i += 2;
                while (i < *n && !(s[i] >= 0x40 && s[i] <= 0x7e)) i++;
            }
            continue;
        }
        if (c == '\r' || c == 0) continue;
        s[o++] = (char)c;
    }
    s[o] = 0;
    *n = o;
}

static void shell_gone(const char *why)
{
    if (rfd >= 0) { ed_unwatch(rfd); close(rfd); }
    if (wfd >= 0) close(wfd);
    rfd = wfd = -1;
    if (spid > 0) { waitpid(spid, NULL, WNOHANG); spid = 0; }
    ed_buf_append(SHBUF, why);
}

static void shell_out(int fd)
{
    char b[4097];
    int n, got = 0;
    for (;;) {
        n = (int)read(fd, b, 4096);
        if (n > 0) { b[n] = 0; clean(b, &n); if (n) ed_buf_append(SHBUF, b); got = 1; continue; }
        if (n == 0) { shell_gone("\n[shell exited]\n"); return; }
        break;                      /* EAGAIN */
    }
    (void)got;
}

static int shell_start(void)
{
    int in[2], out[2];
    char cmd[256], *argv[16];
    const char *sh;
    int n = 0;
    char *t;

    if (spid > 0) return 1;
    sh = getenv("EMC_SHELL");
    if (!sh || !sh[0]) sh = getenv("SHELL");
    if (!sh || !sh[0]) sh = "/bin/sh";
    snprintf(cmd, sizeof cmd, "%s", sh);
    for (t = strtok(cmd, " "); t && n < 15; t = strtok(NULL, " ")) argv[n++] = t;
    argv[n] = NULL;
    if (pipe(in) < 0 || pipe(out) < 0) { ed_msg("shell: pipe failed"); return 0; }
    spid = fork();
    if (spid < 0) { spid = 0; ed_msg("shell: fork failed"); return 0; }
    if (spid == 0) {
        setpgid(0, 0);
        dup2(in[0], 0);
        dup2(out[1], 1);
        dup2(out[1], 2);
        close(in[0]); close(in[1]); close(out[0]); close(out[1]);
        setenv("TERM", "dumb", 1);
        setenv("PAGER", "cat", 1);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(in[0]);
    close(out[1]);
    rfd = out[0];
    wfd = in[1];
    fcntl(rfd, F_SETFL, O_NONBLOCK);
    fcntl(rfd, F_SETFD, FD_CLOEXEC);
    fcntl(wfd, F_SETFD, FD_CLOEXEC);
    ed_watch(rfd, shell_out);
    return 1;
}

static void shell_cmd(void)
{
    int fresh = (spid <= 0);
    ed_buf_switch(SHBUF);
    if (!shell_start()) return;
    if (fresh) ed_buf_append(SHBUF, "$ ");
    ed_goto(ed_lines() - 1, ed_line_len(ed_lines() - 1));
}

static void shell_ret(void)
{
    char line[2048], send[2200];
    const char *l;
    int last = ed_lines() - 1;

    if (spid <= 0) { ed_msg("shell not running (M-x shell)"); return; }
    l = ed_line(last);
    if (!strncmp(l, "$ ", 2)) l += 2;
    snprintf(line, sizeof line, "%s", l);
    ed_goto(last, ed_line_len(last));
    ed_insert("\n");
    /* the printf makes the shell print the next prompt when the line is done */
    snprintf(send, sizeof send, "%s\nprintf '$ '\n", line);
    if (write(wfd, send, strlen(send)) < 0) shell_gone("\n[shell died]\n");
}

static void interrupt(void)
{
    if (spid > 0) { kill(-spid, SIGINT); ed_msg("interrupt sent"); }
}

/* --- TAB: complete the last word of the line as a file name --- */
static char tc[64][256];
static int ntc;
static const char *tcp;

static void tc_add(const char *c)
{
    if (ntc < 64 && !strncmp(c, tcp, strlen(tcp))) {
        snprintf(tc[ntc], sizeof tc[0], "%s", c);
        ntc++;
    }
}

static void shell_tab(void)
{
    int y = ed_y(), x = ed_x(), i, j, l, s0;
    const char *ln = ed_line(y);
    char w[256];

    for (s0 = x; s0 > 0 && ln[s0 - 1] != ' '; s0--)
        ;
    if (x - s0 >= (int)sizeof w) return;
    memcpy(w, ln + s0, (size_t)(x - s0));
    w[x - s0] = 0;
    ntc = 0;
    tcp = w;
    ed_gen_files(w, tc_add);
    if (!ntc) { ed_msg("no match"); return; }
    l = (int)strlen(tc[0]);
    for (i = 1; i < ntc; i++) {
        for (j = 0; j < l && tc[i][j] == tc[0][j]; j++)
            ;
        l = j;
    }
    if (l > (int)strlen(w)) {
        char add[256];
        snprintf(add, sizeof add, "%.*s", l - (int)strlen(w), tc[0] + strlen(w));
        ed_insert(add);
    } else if (ntc > 1) {
        char m[512];
        int len = snprintf(m, sizeof m, "%d matches:", ntc);
        for (i = 0; i < ntc && len < 400; i++) {
            const char *sl = strrchr(tc[i], '/');
            len += snprintf(m + len, sizeof m - (size_t)len, " %s", sl ? sl + 1 : tc[i]);
        }
        ed_msg(m);
    }
}

/* --- M-! : run one command, show output --- */
static void shell_command(void)
{
    char c[512], full[600], line[512];
    FILE *p;
    char *out = NULL;
    size_t n = 0, cap = 0;
    int nl = 0, i;

    if (!ed_prompt_c("shell command: ", c, sizeof c, ed_gen_files) || !c[0]) return;
    snprintf(full, sizeof full, "%s 2>&1", c);
    p = popen(full, "r");
    if (!p) { ed_msg("cannot run"); return; }
    while (fgets(line, sizeof line, p)) {
        size_t k = strlen(line);
        if (n + k + 1 > cap) { cap = (n + k + 1) * 2; out = realloc(out, cap); }
        memcpy(out + n, line, k);
        n += k;
        if (n > (1u << 20)) break;
    }
    pclose(p);
    if (!out) { ed_msg("(no output)"); return; }
    out[n] = 0;
    for (i = 0; i < (int)n; i++) if (out[i] == '\n') nl++;
    if (nl <= 1 && n < 200) {
        if (n && out[n - 1] == '\n') out[n - 1] = 0;
        ed_msg(out);
    } else {
        ed_buf_set("*shell command*", out);
        ed_show("*shell command*");
    }
    free(out);
}

static void shell_stop(void)
{
    if (spid > 0) { kill(-spid, SIGTERM); kill(spid, SIGTERM); }
    shell_gone("\n[shell killed]\n");
}

void init(void)
{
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
