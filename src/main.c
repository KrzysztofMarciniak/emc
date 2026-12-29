/* main.c - emc core entry. buffer, screen, keys, libtcc JIT, script API.
 * every command lives in scripts under EMC_DIR (entrypoint.c loads them). */
#include "core.h"

/* runs before the terminal goes raw so errors stay visible */
static void preflight(void) {
        char p[512], *s;
        const char* d = getenv("EMC_DIR");
        int ok;

        snprintf(p, sizeof p, "%s/emc.h", d ? d : EMC_DIR);
        s = read_all(p);
        if (!s) {
                fprintf(stderr,
                        "emc: cannot read %s (make install, or set EMC_DIR)\n",
                        p);
                exit(1);
        }
        free(s);
        msg[0] = 0;
        ok     = run_src("void init(void){}\n", "init", "selftest");
        if (ok) {
                ok = run_src(
                    "#include <string.h>\n"
                    "void init(void){ (void)strlen(\"x\"); }\n",
                    "init", "selftest-libc");
        }
        if (!ok) {
                fprintf(stderr, "emc: libtcc self-test failed: %s\n", msg);
                fprintf(
                    stderr,
                    "emc: need tcc runtime (libtcc1.a) and libc headers.\n");
                fprintf(stderr,
                        "emc: set EMC_TCC=<dir with libtcc1.a>; "
                        "alpine: apk add tcc tcc-libs musl-dev\n");
                exit(1);
        }
        snprintf(p, sizeof p, "%s/entrypoint.c", d ? d : EMC_DIR);
        s = read_all(p);
        if (!s) {
                fprintf(stderr,
                        "emc: cannot read %s (make install, or set EMC_DIR)\n",
                        p);
                exit(1);
        }
        free(s);
        msg[0] = 0;
}

/* <state>/starting exists while scripts are loading. a start that finds it
 * left over crashed during loading: this one runs in safe mode. */
static void start_marker(int create) {
        char p[600];
        const char* d = recover_dir();
        if (!d[0]) return;
        snprintf(p, sizeof p, "%s/starting", d);
        if (!create) {
                unlink(p);
                return;
        }
        if (access(p, F_OK) == 0) {
                safe_mode = 1;
                setmsg(
                    "safe mode: the previous start crashed while loading "
                    "scripts");
        } else {
                int fd = open(p, O_WRONLY | O_CREAT, 0600);
                if (fd >= 0) close(fd);
        }
}

/* emc [--daemon] [-n|--no-daemon] [files]
 * plain emc connects to a running daemon if there is one, else runs alone */
int main(int argc, char** argv) {
        int k, i, sel, mode = 0, nf = 0, fd;
        char** files =
            (char**)xrealloc(NULL, sizeof(char*) * (size_t)(argc + 1));

        signal(SIGPIPE, SIG_IGN);
        recover_init();
        crash_handlers();
        for (i = 1; i < argc; i++) {
                if (!strcmp(argv[i], "--daemon"))
                        mode = 1;
                else if (!strcmp(argv[i], "-n") ||
                         !strcmp(argv[i], "--no-daemon"))
                        mode = 2;
                else if (!strcmp(argv[i], "--safe"))
                        safe_mode = 1;
                else if (!strcmp(argv[i], "--")) {
                        while (++i < argc) files[nf++] = argv[i];
                } else
                        files[nf++] = argv[i];
        }
        if (mode != 2) {
                fd = sock_connect();
                if (fd >= 0) {
                        if (mode == 1) {
                                close(fd);
                                fprintf(stderr,
                                        "emc: daemon already running\n");
                                return 1;
                        }
                        return client_main(fd, nf, files);
                }
        }
        /* script-visible argv: program name + files (daemon: none) */
        targv    = (char**)xrealloc(NULL, sizeof(char*) * (size_t)(nf + 2));
        targv[0] = argv[0];
        for (i = 0; i < nf && mode != 1; i++) targv[i + 1] = files[i];
        targc = mode == 1 ? 1 : nf + 1;
        if (getenv("EMC_SAFE") && getenv("EMC_SAFE")[0] == '1') safe_mode = 1;
        buf_new("*scratch*");
        buf_load(0);
        preflight();
        start_marker(
            1); /* if we die before the first key, the next start is safe */
        if (mode == 1) {
                if (!daemon_start()) return 1;
        } else
                raw_on();
        ed_load("entrypoint.c");
        if (!safe_mode) config_load_user();
        start_marker(0); /* scripts loaded, the editor is up */
        for (;;) {
                refresh();
                k = read_key();
                floats_on_key(k);
                msg[0] = 0;
                for (i = 0; i < nprefixes; i++) {
                        if (prefixes[i].key == k) {
                                setmsg("prefix-");
                                refresh();
                                k      = prefixes[i].base + read_key();
                                msg[0] = 0;
                                /* no break: a later prefix may chain */
                        }
                }
                if (k == 28 && daemon_mode) {
                        detach_client();
                        continue;
                }
                if (k == 28) exit(0); /* C-\ : emergency exit, always works */
                sel = 0;
                if (k >= SELKEY &&
                    k < SELKEY + 256) { /* shift+arrow: extend selection */
                        k -= SELKEY;
                        sel = 1;
                        if (ed_mark_y() < 0) {
                                ed_mark_set();
                                shiftmark = 1;
                        }
                }
                prevkey = curkey;
                curkey  = k;
                for (i = 0; i < nbb; i++)
                        if (bbinds[i].key == k &&
                            !strcmp(bbinds[i].buf, bufs[curbuf]->name))
                                break;
                if (i < nbb) {
                        undo_begin(0);
                        guard_v(bbinds[i].owner, bbinds[i].fn);
                        if (shiftmark && !sel) ed_mark_clear();
                        continue;
                }
                for (i = 0; i < nbinds; i++)
                        if (binds[i].key == k) break;
                undo_begin(i == nbinds && IS_SELFINS(k));
                if (i < nbinds)
                        guard_v(binds[i].owner, binds[i].fn);
                else if (IS_SELFINS(k)) {
                        if (k < 128)
                                insert_char(k);
                        else
                                insert_cp(k - U(0));
                }
                if (shiftmark && !sel)
                        ed_mark_clear(); /* plain key ends a shift selection */
        }
        return 0;
}
