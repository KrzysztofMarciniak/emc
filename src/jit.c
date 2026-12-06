/* jit.c - libtcc: compile scripts in memory and export the ed_* API to them. */
#include "core.h"
#include <libtcc.h>

#ifdef TCC_RELOCATE_AUTO
#define TCC_RELOC(s) tcc_relocate((s), TCC_RELOCATE_AUTO)
#else
#define TCC_RELOC(s) tcc_relocate((s))
#endif

#define EXPORT(f) tcc_add_symbol(s, #f, (void *)f)

static const char *hdr = "#include \"emc.h\"\n#line 1\n";

static void errf(void *o, const char *m)
{
    (void)o;
    snprintf(msg, sizeof msg, "%s: %s", curfile, m);
}

/* compile src to memory and call entry(). states are never freed:
 * bound functions must stay alive. returns 1 on success. */
int run_src(const char *src, const char *entry, const char *file)
{
    TCCState *s;
    char *full;
    void (*f)(void);
    const char *lp;

    snprintf(curfile, sizeof curfile, "%s", file);
    s = tcc_new();
    if (!s) { setmsg("tcc_new failed"); return 0; }
    tcc_set_error_func(s, NULL, errf);
    lp = getenv("EMC_TCC");
#ifdef TCC_LIBDIR
    if (!lp) lp = TCC_LIBDIR;
#endif
    if (lp) tcc_set_lib_path(s, lp);
    tcc_set_output_type(s, TCC_OUTPUT_MEMORY);
    lp = getenv("EMC_DIR");
    tcc_add_include_path(s, lp ? lp : EMC_DIR);
    EXPORT(ed_x); EXPORT(ed_y); EXPORT(ed_lines); EXPORT(ed_rows);
    EXPORT(ed_line); EXPORT(ed_file); EXPORT(ed_setfile); EXPORT(ed_goto);
    EXPORT(ed_insert); EXPORT(ed_delete); EXPORT(ed_clear);
    EXPORT(ed_modified); EXPORT(ed_set_modified); EXPORT(ed_recenter);
    EXPORT(ed_msg); EXPORT(ed_prompt); EXPORT(ed_bind); EXPORT(ed_prefix);
    EXPORT(ed_prevkey); EXPORT(ed_load); EXPORT(ed_eval); EXPORT(ed_argc);
    EXPORT(ed_argv); EXPORT(ed_quit);
    EXPORT(ed_buf_switch); EXPORT(ed_buf_exists); EXPORT(ed_buf_kill);
    EXPORT(ed_buf_count); EXPORT(ed_buf_name); EXPORT(ed_buf_file);
    EXPORT(ed_buf_modified); EXPORT(ed_buf_cur); EXPORT(ed_buf_prev);
    EXPORT(ed_prompt_c); EXPORT(ed_gen_buffers); EXPORT(ed_gen_commands);
    EXPORT(ed_gen_files);
    EXPORT(ed_win_count); EXPORT(ed_split); EXPORT(ed_win_next);
    EXPORT(ed_win_close); EXPORT(ed_win_only); EXPORT(ed_show);
    EXPORT(ed_modcount); EXPORT(ed_line_len); EXPORT(ed_text); EXPORT(ed_range);
    EXPORT(ed_replace); EXPORT(ed_hl_add); EXPORT(ed_hl_clear);
    EXPORT(ed_watch); EXPORT(ed_unwatch); EXPORT(ed_idle);
    EXPORT(ed_bind_buf); EXPORT(ed_buf_append); EXPORT(ed_buf_set);
    EXPORT(ed_find_file);
    EXPORT(ed_mark_set); EXPORT(ed_mark_clear); EXPORT(ed_mark_y); EXPORT(ed_mark_x);
    EXPORT(ed_zoom_get); EXPORT(ed_zoom_set); EXPORT(ed_center_cursor_get); EXPORT(ed_center_cursor_set);
    EXPORT(ed_center_text_get); EXPORT(ed_center_text_set);
    EXPORT(ed_select_mode_get); EXPORT(ed_select_mode_set);
    EXPORT(ed_virt_add); EXPORT(ed_virt_clear);
    EXPORT(ed_undo); EXPORT(ed_redo); EXPORT(ed_daemon); EXPORT(ed_kill); EXPORT(ed_thread);
    EXPORT(ed_defun); EXPORT(ed_call); EXPORT(ed_cmd_count); EXPORT(ed_cmd_name);
    EXPORT(ed_get_max_buffer_length_name); EXPORT(ed_get_max_filename_length);
    EXPORT(ed_get_max_path_length);
    full = (char *)xrealloc(NULL, strlen(hdr) + strlen(src) + 1);
    strcpy(full, hdr);
    strcat(full, src);
    if (tcc_compile_string(s, full) < 0 || TCC_RELOC(s) < 0) {
        free(full);
        tcc_delete(s);
        return 0;
    }
    free(full);
    f = (void (*)(void))tcc_get_symbol(s, entry);
    if (f) f();
    return 1;
}

int run_file(const char *path)
{
    char *s = read_all(path);
    int r;
    if (!s) return -1;
    r = run_src(s, "init", path);
    free(s);
    return r;
}
