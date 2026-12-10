/* jit.c - libtcc: compile scripts in memory and export the ed_* API to them. */
#include <libtcc.h>

#include "core.h"

#ifdef TCC_RELOCATE_AUTO
#define TCC_RELOC(s) tcc_relocate((s), TCC_RELOCATE_AUTO)
#else
#define TCC_RELOC(s) tcc_relocate((s))
#endif

static const char* hdr = "#include \"emc.h\"\n#line 1\n";

int load_errors;

static void errf(void* o, const char* m) {
        (void)o;
        load_errors++;
        snprintf(msg, sizeof msg, "%s: %s", curfile, m);
        if (nbufs > 0) { /* every load error is kept, the message line only
                            shows the last */
                ed_buf_append("*startup-log*", msg);
                ed_buf_append("*startup-log*", "\n");
        }
}

/* compile src to memory and call entry(). states are never freed:
 * bound functions must stay alive. returns 1 on success. */
int run_src(const char* src, const char* entry, const char* file) {
        TCCState* s;
        char* full;
        void (*f)(void);
        const char* lp;

        snprintf(curfile, sizeof curfile, "%s", file);
        s = tcc_new();
        if (!s) {
                setmsg("tcc_new failed");
                return 0;
        }
        tcc_set_error_func(s, NULL, errf);
        lp = getenv("EMC_TCC");
#ifdef TCC_LIBDIR
        if (!lp) lp = TCC_LIBDIR;
#endif
        if (lp) tcc_set_lib_path(s, lp);
        tcc_set_output_type(s, TCC_OUTPUT_MEMORY);
        lp = getenv("EMC_DIR");
        tcc_add_include_path(s, lp ? lp : EMC_DIR);
#define API(f) tcc_add_symbol(s, #f, (void*)f);
#include "api.def"
#undef API
        full = (char*)xrealloc(NULL, strlen(hdr) + strlen(src) + 1);
        strcpy(full, hdr);
        strcat(full, src);
        if (tcc_compile_string(s, full) < 0 || TCC_RELOC(s) < 0) {
                free(full);
                tcc_delete(s);
                return 0;
        }
        free(full);
        f = (void (*)(void))tcc_get_symbol(s, entry);
        if (f && guard_v(owner_register(file), f) != 0) {
                load_errors++;
                return 0;
        } /* init crashed or hung */
        return 1;
}

int run_file(const char* path) {
        char* s = read_all(path);
        int r;
        if (!s) return -1;
        r = run_src(s, "init", path);
        free(s);
        return r;
}
