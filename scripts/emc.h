/* emc.h - script API. emc injects this into every script automatically;
 * include it yourself so clangd/IDEs know the API:  #include "emc.h" */
#ifndef EMC_H
#define EMC_H

#ifndef C
#define C(k) ((k) & 31)
#endif
#ifndef M
#define M(k) (256 + (k))
#endif
#ifndef CX
#define CX(k) (1000 + (k))
#endif
#ifndef CC
#define CC(k) (2000 + (k))
#endif
/* a typed non-ASCII character: ed_bind(U(0x3bb), fn) binds lambda */
#ifndef U
#define U(cp) (0x200000 + (cp))
#endif

/* text. x is a byte offset into the line; text is UTF-8 (or any bytes) and
 * is never converted. ed_goto moves into the middle of a character to its
 * start, ed_delete(n) removes n bytes rounded up to a whole character. */
int ed_x(void);
int ed_y(void);
int ed_lines(void);
int ed_rows(void);
const char *ed_line(int y);
void ed_goto(int y, int x);
void ed_insert(const char *s);
void ed_delete(int n);
void ed_clear(void);
void ed_recenter(void);

/* file / state */
const char *ed_file(void);
void ed_setfile(const char *f);
int ed_modified(void);
void ed_set_modified(int m);

/* limits of the core, as array sizes (NUL included). use these instead of
 * hard-coded numbers: a name longer than the buffer-name size is truncated. */
int ed_get_max_buffer_length_name(void);
int ed_get_max_filename_length(void);
int ed_get_max_path_length(void);        /* any absolute path */

/* buffers */
int ed_buf_switch(const char *n);
int ed_buf_exists(const char *n);
int ed_buf_kill(const char *n);
int ed_buf_count(void);
const char *ed_buf_name(int i);
const char *ed_buf_file(int i);
int ed_buf_modified(int i);
const char *ed_buf_cur(void);
const char *ed_buf_prev(void);

/* commands / keys */
void ed_defun(const char *name, void (*fn)(void));
int ed_call(const char *name);
int ed_cmd_count(void);
const char *ed_cmd_name(int i);
void ed_bind(int key, void (*fn)(void));
void ed_prefix(int key, int base);
int ed_prevkey(void);

/* ui / system */
void ed_msg(const char *s);
int ed_prompt(const char *p, char *buf, int n);
int ed_load(const char *name);
int ed_eval(const char *code);
int ed_argc(void);
const char *ed_argv(int i);
void ed_quit(void);      /* daemon: detach this client, session keeps running */
void ed_kill(void);      /* really exit, daemon included */
int ed_daemon(void);     /* 1 when running as --daemon */
int ed_undo(void);       /* undo / redo one command; 1 if it did something */
int ed_redo(void);
/* run work(arg) on a new thread; done(arg) (may be NULL) then runs on the
 * editor thread. work() must not call any ed_* function. 1 = started. */
int ed_thread(void (*work)(void *), void *arg, void (*done)(void *));

/* prompt with TAB completion. gen(text, add) calls add(full_string) for
 * every candidate; the core keeps those starting with the typed text. */
typedef void (*ed_gen_fn)(const char *text, void (*add)(const char *));
int ed_prompt_c(const char *p, char *buf, int n, ed_gen_fn gen);
void ed_gen_buffers(const char *text, void (*add)(const char *));
void ed_gen_commands(const char *text, void (*add)(const char *));
void ed_gen_files(const char *text, void (*add)(const char *));


/* more text api: positions are (line, byte column), 0-based */
int ed_line_len(int y);
char *ed_text(void);                                  /* malloc'd; free() it */
char *ed_range(int y0, int x0, int y1, int x1);       /* malloc'd; free() it */
void ed_replace(int y0, int x0, int y1, int x1, const char *s);
int ed_modcount(void);                                /* bumps on every edit; per buffer */
int ed_find_file(const char *path);                   /* open/switch to a file */
void ed_buf_append(const char *name, const char *text); /* no buffer switch */
void ed_buf_set(const char *name, const char *text);

/* highlights: sgr is an SGR param string, e.g. "4;31". tag groups spans so
 * a script can clear only its own (tag < 0 clears all in the buffer). */
void ed_hl_add(int tag, int y, int x0, int x1, const char *sgr);
void ed_hl_clear(int tag);

/* event loop: fd watchers, idle hook (after 100ms w/o input), buffer keys */
void ed_watch(int fd, void (*fn)(int fd));
void ed_unwatch(int fd);
void ed_idle(void (*fn)(void));
void ed_bind_buf(const char *buf, int key, void (*fn)(void));

/* windows: vertical = 1 puts the new window side by side, 0 stacks it */
int ed_split(int vertical);
void ed_win_next(void);
int ed_win_close(void);
void ed_win_only(void);
int ed_win_count(void);
void ed_show(const char *buf);          /* show buf in another window */

/* selection: mark..cursor is highlighted while the mark is set.
 * ed_mark_y() is -1 when there is no mark in the current buffer. */
void ed_mark_set(void);
void ed_mark_clear(void);
int ed_mark_y(void);
int ed_mark_x(void);

/* zoom: the current window fills the screen. center-cursor: the cursor line
 * stays in the middle of the window. center-text: the current buffer is drawn
 * width columns wide, with blank margins on both sides (0 = off); it is a
 * per-buffer setting. */
int ed_zoom_get(void);
void ed_zoom_set(int on);
int ed_center_cursor_get(void);
void ed_center_cursor_set(int on);
int ed_center_text_get(void);
void ed_center_text_set(int width);
/* wrap: long lines of the current buffer continue on the next screen row
 * instead of scrolling sideways (per buffer, the text is unchanged) */
int ed_wrap_get(void);
void ed_wrap_set(int on);

/* select mode, for menu-like buffers (by name, the buffer need not exist
 * yet): the whole cursor line is highlighted and follows the cursor. */
void ed_select_mode_set(const char *buf, int on);
int ed_select_mode_get(const char *buf);

/* virtual text: shown in front of byte column x of line y in the current
 * buffer, but not part of it (no cursor stop, never saved). for hints such
 * as parameter names:  strcpy(dst: p, src: s).  sgr like ed_hl_add, NULL =
 * dim italic. tag < 0 clears every virtual text in the buffer. positions
 * do not follow edits: the script that adds them refreshes them. */
void ed_virt_add(int tag, int y, int x, const char *text, const char *sgr);
void ed_virt_clear(int tag);

/* ---------- UTF-8 ----------
 * columns are byte offsets; these move and measure by character. an invalid
 * byte is a character of length 1 (code point -1) and is kept as is. */
int ed_char_len(int y, int x);          /* bytes of the character at x; 0 at end of line */
int ed_char_next(int y, int x);         /* byte offset of the next character boundary */
int ed_char_prev(int y, int x);         /* ... of the previous one */
int ed_char_at(int y, int x);           /* code point; -1 invalid byte; 0 at end of line */
int ed_col(int y, int x);               /* display column of byte x (tabs, wide chars) */
int ed_x_at_col(int y, int col);        /* byte offset of the character covering a column */
void ed_delete_chars(int n);            /* delete n whole characters after the cursor */
int ed_utf8_decode(const char *s, int *cp);     /* length; *cp = code point or -1 */
int ed_utf8_encode(int cp, char *out);          /* out[4]; length, 0 if cp is invalid */
int ed_utf8_valid(const char *s, int n);        /* n < 0: up to the NUL */
int ed_cp_width(int cp);                /* cells on screen: 0, 1, 2 (control 2, invalid byte 4) */
int ed_is_word(int cp);                 /* letters, digits, '_' and non-ASCII letters */

/* ---------- paths ---------- */
int ed_path_expand(const char *in, char *out, int n);   /* "~" -> $HOME; 1 = ok, 0 = out too small */
int ed_path_abs(const char *in, char *out, int n);      /* absolute; symlinks resolved if it exists */
int ed_path_rel(const char *path, const char *base, char *out, int n);  /* base NULL: cwd */
int ed_path_same(const char *a, const char *b);         /* same file? */
int ed_uri_from_path(const char *path, char *out, int n);       /* file:// URI */
int ed_path_from_uri(const char *uri, char *out, int n);

/* ---------- string builder ---------- */
typedef struct EdSb EdSb;
EdSb *ed_sb_new(void);
void ed_sb_put(EdSb *s, const char *p, int n);
void ed_sb_s(EdSb *s, const char *p);
void ed_sb_fmt(EdSb *s, const char *fmt, ...);
const char *ed_sb_str(EdSb *s);         /* NUL terminated; valid until the next append */
int ed_sb_len(EdSb *s);
void ed_sb_free(EdSb *s);

/* ---------- JSON ----------
 * parse and write touch no editor state and may run in an ed_thread worker.
 * limits: nesting 64, input 16 MB. strict syntax; \u0000 and lone surrogates
 * become U+FFFD; the writer turns invalid UTF-8 into U+FFFD.
 *
 *   EdJson *j = ed_json_parse(line, -1, err, sizeof err);   NULL on error
 *   const char *c = ed_json_str(ed_json_path(j, "choices.0.delta.content"), "");
 *   ed_json_free(j);                                        c is invalid after this
 *
 *   EdJw *w = ed_jw_new();
 *   ed_jw_obj(w); ed_jw_kstr(w, "model", m); ed_jw_key(w, "n"); ed_jw_int(w, 3); ed_jw_end(w);
 *   char *body = ed_jw_done(w);                             free(body) */
enum { ED_JNULL, ED_JBOOL, ED_JNUM, ED_JSTR, ED_JARR, ED_JOBJ };
typedef struct EdJson EdJson;
EdJson *ed_json_parse(const char *s, int n, char *err, int errsz);
void ed_json_free(EdJson *root);
int ed_json_type(EdJson *j);                            /* -1 for NULL */
EdJson *ed_json_get(EdJson *obj, const char *key);
EdJson *ed_json_at(EdJson *arr_or_obj, int i);
int ed_json_len(EdJson *j);
const char *ed_json_key(EdJson *obj, int i);
EdJson *ed_json_path(EdJson *j, const char *path);      /* "a.b.0.c" */
const char *ed_json_str(EdJson *j, const char *def);
long ed_json_int(EdJson *j, long def);
double ed_json_num(EdJson *j, double def);
int ed_json_bool(EdJson *j, int def);

typedef struct EdJw EdJw;
EdJw *ed_jw_new(void);
void ed_jw_obj(EdJw *w);
void ed_jw_arr(EdJw *w);
void ed_jw_end(EdJw *w);
void ed_jw_key(EdJw *w, const char *key);
void ed_jw_str(EdJw *w, const char *s);
void ed_jw_int(EdJw *w, long n);
void ed_jw_num(EdJw *w, double d);
void ed_jw_bool(EdJw *w, int b);
void ed_jw_null(EdJw *w);
void ed_jw_raw(EdJw *w, const char *json);              /* already valid JSON */
void ed_jw_kstr(EdJw *w, const char *key, const char *s);
void ed_jw_kint(EdJw *w, const char *key, long n);
char *ed_jw_done(EdJw *w);                              /* malloc'd; NULL on misuse */

/* ---------- child processes ----------
 * run a program, get its output through on_data. no fork/pipe/waitpid code
 * in scripts: the core reads the pipe in the editor's own loop, reaps the
 * child, and enforces the limits. the child gets its own process group, no
 * terminal, stdin from /dev/null unless stdin_pipe. callbacks run on the
 * editor thread; the EdProc pointer is invalid after on_exit returns.
 *
 *   static void got(EdProc *p, const char *b, int n) { ed_buf_append("*out*", b); }   (b is NUL terminated)
 *   const char *argv[] = { "sh", "-c", "make 2>&1", NULL };
 *   EdProcOpts o = { 0 };  o.on_data = got;  o.timeout_ms = 60000;
 *   ed_proc_start(argv, &o);
 */
typedef struct EdProc EdProc;
typedef struct EdProcOpts {
    int stdin_pipe;                     /* 1: ed_proc_write feeds its stdin */
    int merge_stderr;                   /* 1: stderr goes to on_data too (else it is dropped) */
    const char *cwd;                    /* NULL: the editor's */
    long max_output;                    /* bytes; 0 = 8 MB, -1 = no limit. more: the process is killed */
    int timeout_ms;                     /* 0 = none. SIGTERM, then SIGKILL after 1 s */
    void (*on_data)(EdProc *p, const char *buf, int n);
    void (*on_exit)(EdProc *p, int status);     /* status as waitpid; 127 << 8 = could not run */
    void *user;
} EdProcOpts;
EdProc *ed_proc_start(const char *const argv[], const EdProcOpts *o);  /* NULL on failure */
int ed_proc_write(EdProc *p, const char *buf, int n);   /* queued, never blocks; 0 = no stdin pipe */
void ed_proc_close_stdin(EdProc *p);                    /* after the queued data is written */
void ed_proc_stop(EdProc *p);                           /* SIGTERM to its group, SIGKILL after 1 s */
void ed_proc_stop_all(void);
int ed_proc_pid(EdProc *p);
void *ed_proc_user(EdProc *p);

/* ---------- threads, safe saving, recovery ----------
 * ed_thread: run work(arg) on one of 4 worker threads, then done(arg) on the
 * editor thread. work must not call ed_* or touch editor state. 0 = queue full.
 * ed_job: the same for work that belongs to a buffer; done(arg, ok) gets ok = 0
 * when the buffer was killed meanwhile (drop the result).
 * ed_snapshot: a copy of a buffer's text for a worker to read.
 *
 * safe save from a script:
 *   EdSnap *s = ed_snapshot(name);              (editor thread)
 *   ... worker: ed_write_file(path, s->text, s->n, err, sizeof err)
 *   ... done:   if (ok) { ed_buf_clean(name, s->modcount); ed_buf_stamp(name); }  ed_snap_free(s);
 * modified buffers are also autosaved to ed_state_dir() by the core. */
typedef struct { char *text; int n, modcount, buf_id; } EdSnap;
int ed_job(int buf_id, void (*work)(void *), void *arg, void (*done)(void *arg, int ok));
int ed_buf_id(const char *name);                        /* 0 if no such buffer */
EdSnap *ed_snapshot(const char *name);                  /* NULL if no such buffer */
void ed_snap_free(EdSnap *s);
int ed_write_file(const char *path, const char *data, int n, char *err, int errsz);  /* atomic; 0 = ok */
int ed_buf_clean(const char *name, int modcount);       /* unmodified, if modcount still matches */
void ed_buf_stamp(const char *name);                    /* remember the file as it is on disk */
int ed_buf_disk_changed(const char *name);              /* changed on disk since read / saved? */
const char *ed_state_dir(void);                         /* recovery files; "" if unusable */

int ed_safe(void);                                      /* 1 in safe mode: load only what is essential */

const char *ed_msg_text(void);                          /* what the message line shows now ("" if nothing) */

/* ---------- floating windows ----------
 * a box with a buffer's text on top of the normal windows (hover info,
 * completion lists, previews). it never takes keys and the cursor stays in
 * the window you were in. without ED_FLOAT_STICKY it closes on the next key;
 * sticky ones close with C-g, ed_float_close, or when their buffer is killed.
 * y, x, h, w are screen cells including the border; h or w 0 = fit the text.
 * returns an id (> 0), 0 if there is no such buffer or no free slot.
 *
 *   ed_buf_set("*hover*", text);
 *   ed_float_at_cursor("*hover*", ED_FLOAT_BORDER);
 */
enum { ED_FLOAT_BORDER = 1, ED_FLOAT_STICKY = 2, ED_FLOAT_WRAP = 4 };
int ed_float_open(const char *buf, int y, int x, int h, int w, int flags);
int ed_float_at_cursor(const char *buf, int flags);     /* below the cursor, above if there is no room */
void ed_float_close(int id);
void ed_float_close_all(void);
int ed_float_count(void);
void ed_float_scroll(int id, int lines);                /* lines may be negative */
void ed_float_title(int id, const char *title);         /* shown in the top border */

/* ---------- configuration ----------
 * reload the default scripts (and ~/.emc.c unless safe) while emc runs.
 * every script registration is dropped first, children of the old scripts are
 * stopped, highlights and virtual text are cleared. if the defaults fail to
 * load (compile error, crash) the previous setup is put back untouched.
 * safe = 1: defaults only, ~/.emc.c is skipped (a broken config can not hurt).
 * returns 1 when the new configuration is active, 0 when it was rolled back. */
int ed_config_restart(int safe);

#endif
