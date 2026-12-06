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

/* text */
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

#endif
