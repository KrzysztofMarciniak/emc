/* main.c - emc core entry. buffer, screen, keys, libtcc JIT, script API.
 * every command lives in scripts under EMC_DIR (entrypoint.c loads them). */
#include "core.h"

/* runs before the terminal goes raw so errors stay visible */
static void preflight(void)
{
    char p[512], *s;
    const char *d = getenv("EMC_DIR");
    int ok;

    snprintf(p, sizeof p, "%s/emc.h", d ? d : EMC_DIR);
    s = read_all(p);
    if (!s) {
        fprintf(stderr, "emc: cannot read %s (make install, or set EMC_DIR)\n", p);
        exit(1);
    }
    free(s);
    msg[0] = 0;
    ok = run_src("void init(void){}\n", "init", "selftest");
    if (ok) {
        ok = run_src("#include <string.h>\n"
                     "void init(void){ (void)strlen(\"x\"); }\n",
                     "init", "selftest-libc");
    }
    if (!ok) {
        fprintf(stderr, "emc: libtcc self-test failed: %s\n", msg);
        fprintf(stderr, "emc: need tcc runtime (libtcc1.a) and libc headers.\n");
        fprintf(stderr, "emc: set EMC_TCC=<dir with libtcc1.a>; "
                        "alpine: apk add tcc tcc-libs musl-dev\n");
        exit(1);
    }
    snprintf(p, sizeof p, "%s/entrypoint.c", d ? d : EMC_DIR);
    s = read_all(p);
    if (!s) {
        fprintf(stderr, "emc: cannot read %s (make install, or set EMC_DIR)\n", p);
        exit(1);
    }
    free(s);
    msg[0] = 0;
}

int main(int argc, char **argv)
{
    char p[512], *s, *h;
    int k, i, sel;

    signal(SIGPIPE, SIG_IGN);
    targc = argc;
    targv = argv;
    buf_new("*scratch*");
    buf_load(0);
    preflight();
    raw_on();
    ed_load("entrypoint.c");
    h = getenv("HOME");
    if (h) {
        snprintf(p, sizeof p, "%s/.emc.c", h);
        s = read_all(p);
        if (s) { run_src(s, "init", p); free(s); }
    }
    for (;;) {
        refresh();
        k = read_key();
        msg[0] = 0;
        for (i = 0; i < nprefixes; i++) {
            if (prefixes[i].key == k) {
                setmsg("prefix-");
                refresh();
                k = prefixes[i].base + read_key();
                msg[0] = 0;
                break;
            }
        }
        if (k == 28) exit(0); /* C-\ : emergency exit, always works */
        sel = 0;
        if (k >= SELKEY && k < SELKEY + 256) {      /* shift+arrow: extend selection */
            k -= SELKEY;
            sel = 1;
            if (ed_mark_y() < 0) { ed_mark_set(); shiftmark = 1; }
        }
        prevkey = curkey;
        curkey = k;
        for (i = 0; i < nbb; i++)
            if (bbinds[i].key == k && !strcmp(bbinds[i].buf, bufs[curbuf]->name)) break;
        if (i < nbb) { bbinds[i].fn(); if (shiftmark && !sel) ed_mark_clear(); continue; }
        for (i = 0; i < nbinds; i++)
            if (binds[i].key == k) break;
        if (i < nbinds) binds[i].fn();
        else if ((k >= 32 && k < 127) || (k >= 128 && k < 256)) insert_char(k);
        if (shiftmark && !sel) ed_mark_clear();     /* plain key ends a shift selection */
    }
    return 0;
}
