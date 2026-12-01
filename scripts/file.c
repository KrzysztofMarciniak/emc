/* file.c - open (one buffer per file), save, quit. opens argv[1] at startup. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int any_modified(void)
{
    int i;
    for (i = 0; i < ed_buf_count(); i++)
        if (ed_buf_modified(i)) return 1;
    return 0;
}

static void open_path(const char *f)
{
    FILE *fp;
    char *b, name[64];
    const char *base;
    size_t n = 0, cap = 4096;
    int c, i;

    for (i = 0; i < ed_buf_count(); i++)
        if (ed_buf_file(i)[0] && !strcmp(ed_buf_file(i), f)) {
            ed_buf_switch(ed_buf_name(i));
            return;
        }
    base = strrchr(f, '/');
    base = base ? base + 1 : f;
    snprintf(name, sizeof name, "%s", base);
    for (i = 2; ed_buf_exists(name); i++)
        snprintf(name, sizeof name, "%.50s<%d>", base, i);

    ed_buf_switch(name);
    ed_setfile(f);
    fp = fopen(f, "rb");
    if (!fp) { ed_msg("(new file)"); return; }
    b = malloc(cap);
    while ((c = fgetc(fp)) != EOF) {
        if (c == '\r') continue;
        if (n + 2 > cap) { cap *= 2; b = realloc(b, cap); }
        b[n++] = (char)c;
    }
    fclose(fp);
    if (n && b[n - 1] == '\n') n--;
    b[n] = 0;
    ed_insert(b);
    free(b);
    ed_goto(0, 0);
    ed_set_modified(0);
}

static void save(void)
{
    char p[256];
    FILE *fp;
    int i;

    if (!ed_file()[0]) {
        if (!ed_prompt("write file: ", p, sizeof p) || !p[0]) return;
        ed_setfile(p);
    }
    fp = fopen(ed_file(), "wb");
    if (!fp) { ed_msg("cannot write file"); return; }
    for (i = 0; i < ed_lines(); i++) {
        fputs(ed_line(i), fp);
        fputc('\n', fp);
    }
    fclose(fp);
    ed_set_modified(0);
    ed_msg("saved");
}

static void open_cmd(void)
{
    char p[256];
    if (ed_prompt("find file: ", p, sizeof p) && p[0]) open_path(p);
}

static void quit(void)
{
    char a[8];
    if (any_modified()) {
        if (!ed_prompt("modified buffers exist, quit? (y/n): ", a, sizeof a) || a[0] != 'y')
            return;
    }
    ed_quit();
}

void init(void)
{
    ed_bind(CX(C('s')), save);
    ed_bind(CX(C('f')), open_cmd);
    ed_bind(CX(C('c')), quit);
    ed_defun("save-buffer", save);
    ed_defun("find-file", open_cmd);
    ed_defun("save-buffers-kill-emacs", quit);
    if (ed_argc() > 1) open_path(ed_argv(1));
}
