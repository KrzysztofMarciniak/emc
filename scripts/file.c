/* file.c - open (one buffer per file), save, quit. opens argv[1] at startup. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emc.h"

static int any_modified(void) {
        int i;
        for (i = 0; i < ed_buf_count(); i++)
                if (ed_buf_modified(i)) return 1;
        return 0;
}

static void open_path(const char* in) { ed_find_file(in); }

/* saving: the text is copied (ed_snapshot), written atomically by a worker
 * thread (temp file, fsync, rename: a crash or a full disk never leaves a half
 * written file), and the buffer is marked clean only if nothing was typed
 * meanwhile. the editor stays responsive on slow disks. */
typedef struct {
        char name[64], path[256], err[160];
        char* data;
        int len, modcount, rc;
} Save;

static void save_work(void* a) {
        Save* s = (Save*)a;
        s->rc = ed_write_file(s->path, s->data, s->len, s->err, sizeof s->err);
}

static void save_done(void* a, int buffer_alive) {
        Save* s = (Save*)a;
        char m[300];

        if (s->rc != 0) {
                ed_msg(s->err[0] ? s->err : "save failed");
        } else if (!buffer_alive) {
                snprintf(m, sizeof m, "saved %s (buffer was closed)", s->path);
                ed_msg(m);
        } else {
                ed_buf_stamp(s->name);
                if (ed_buf_clean(s->name, s->modcount))
                        snprintf(m, sizeof m, "saved %s", s->path);
                else
                        snprintf(m, sizeof m, "saved %s (changed since)",
                                 s->path);
                ed_msg(m);
        }
        free(s->data);
        free(s);
}

static void save(void) {
        char p[ed_get_max_filename_length()], a[8];
        const char* name = ed_buf_cur();
        EdSnap* snap;
        Save* s;

        if (!*ed_file()) {
                if (!ed_prompt_c("write file: ", p, sizeof p, ed_gen_files) ||
                    !p[0])
                        return;
                ed_setfile(p);
        } else if (ed_buf_disk_changed(name) &&
                   (!ed_prompt("file changed on disk, overwrite? (y/n): ", a,
                               sizeof a) ||
                    (a[0] != 'y' && a[0] != 'Y'))) {
                ed_msg("not saved: file changed on disk");
                return;
        }
        snap = ed_snapshot(name);
        if (!snap) return;
        s       = (Save*)calloc(1, sizeof *s);
        s->data = (char*)malloc((size_t)snap->n + 2);
        memcpy(s->data, snap->text, (size_t)snap->n);
        s->data[snap->n] = '\n'; /* files end with a newline */
        s->len           = snap->n + 1;
        s->modcount      = snap->modcount;
        snprintf(s->name, sizeof s->name, "%s", name);
        snprintf(s->path, sizeof s->path, "%s", ed_file());
        ed_snap_free(snap);
        if (!ed_job(ed_buf_id(name), save_work, s, save_done)) {
                ed_msg("too many background jobs, try again");
                free(s->data);
                free(s);
                return;
        }
        ed_msg("saving...");
}

static void open_cmd(void) {
        char p[ed_get_max_filename_length()];
        if (ed_prompt_c("find file: ", p, sizeof p, ed_gen_files) && p[0])
                open_path(p);
}

static void kill_daemon(void) {
        char a[8];
        if (any_modified() &&
            (!ed_prompt("modified buffers exist, stop daemon? (y/n): ", a,
                        sizeof a) ||
             (a[0] != 'y' && a[0] != 'Y')))
                return;
        ed_kill();
}

static void quit(void) {
        char a[8];
        if (ed_daemon()) { /* the session lives on; this only detaches */
                ed_quit();
                return;
        }
        if (any_modified()) {
                if (!ed_prompt("modified buffers exist, quit? (y/n): ", a,
                               sizeof a) ||
                    (a[0] != 'y' && a[0] != 'Y'))
                        return;
        }
        ed_quit();
}

void init(void) {
        ed_bind(CX(C('s')), save);
        ed_bind(CX(C('f')), open_cmd);
        ed_bind(CX(C('c')), quit);
        ed_defun("save-buffer", save);
        ed_defun("find-file", open_cmd);
        ed_defun("save-buffers-kill-emacs", quit);
        ed_defun("kill-daemon", kill_daemon);
        if (ed_argc() > 1) open_path(ed_argv(1));
}
