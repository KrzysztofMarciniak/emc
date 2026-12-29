/* core.h - emc core internals shared by the files under src/ and src/api/.
 * the script-facing API is declared in scripts/emc.h, included below so
 * every ed_* definition is checked against its public prototype. */
#ifndef CORE_H
#define CORE_H

#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "../scripts/emc.h"

#ifndef EMC_DIR
#define EMC_DIR "/usr/local/share/emc"
#endif

typedef struct {
        char* s;
        int n;
} Row;

typedef struct {
        char* b;
        int n, cap;
} Buf;

typedef struct {
        int key;
        void (*fn)(void);
        int owner;
} Bind;

typedef struct {
        int key, base;
} Prefix;

/* undo record: text s (n bytes) was inserted (ins=1) or deleted (ins=0)
 * at line y, byte x. ey/ex = end of the inserted text (for merging).
 * cy/cx = cursor before the command that made it. grp = command id. */
typedef struct {
        int y, x, ey, ex, ins, n, grp, cy, cx;
        char* s;
} URec;

typedef struct {
        URec* r;
        int n, cap;
} UStack;

typedef struct {
        UStack u, re;
        int saved;
        long bytes;
} Undo;

typedef struct {
        char name[64], fname[256];
        Row* rows;
        int nrows, cx, cy, roff, coff, dirty, modcount, ctext_w, wrap;
        Undo* undo;
        int id;      /* never reused, so a worker can tell a killed buffer */
        int stamped; /* file stamp below is valid */
        long fmtime, fsize, fino; /* the file as last read or written */
        int rec_mod, rec_pending,
            rec_exists; /* autosave: modcount last written, job running, file
                           there */
        int last_mod;   /* modcount last seen by the autosave timer */
        long last_change, rec_time; /* ms (monotonic) */
} Buffer;

typedef struct {
        char name[48];
        void (*fn)(void);
        int owner;
} Cmd;

typedef struct {
        int buf, tag, y, x0, x1;
        char sgr[16];
} Span;

typedef struct {
        int buf, tag, y, x;
        char* text;
        char sgr[16];
} Virt;

typedef struct {
        int fd;
        void (*fn)(int);
        int owner;
} Watch;

typedef struct {
        void (*fn)(void);
        int owner;
} Idle;

/* a terminal attached to the daemon. every client sees the same session */
typedef struct {
        int fd, rows, cols;
} Client;
typedef struct Node Node;

struct Node {
        Node *a, *b, *par;
        int vert, win, y, x, h, w;
        int fix; /* side panel: fixed width, 0 = normal */
};

typedef struct {
        int used, buf, cx, cy, roff, coff;
        Node* node;
} Win;

/* screen cell: w = 1 normal, 2 = left half of a wide char, 0 = right half
 * (draws nothing). cp2 = one combining mark drawn after cp. */
typedef struct {
        unsigned cp, cp2;
        short sp;
        unsigned char w;
} Cell;

typedef struct {
        char buf[64];
        int key;
        void (*fn)(void);
        int owner;
} BBind;

#define MAXBUF 64
#define MAXCLI 16
#define MAXCAND 256
#define MAXSPAN 4096
#define MAXWIN 16
#define MAXVIRT 4096
#define MAXSEL 32
#define VIRTSP 100 /* cell.sp <= -VIRTSP: virt index -sp-VIRTSP */
#define MAXPATH 4096
#define SELKEY 3000 /* shifted arrows: SELKEY + plain key */

/* growable arrays. the array pointer, its count and its capacity are three
 * variables; VEC_ADD makes room and returns the new slot, VEC_FIND leaves i
 * == n when nothing matches:
 *     VEC_FIND(i, nbinds, binds[i].key == key);
 *     if (i == nbinds) VEC_ADD(binds, nbinds, capbinds)->key = key; */
void* vec_grow(void* p, int* cap, int need, size_t size);
#define VEC_ADD(a, n, cap)                                               \
        ((void)((n) >= (cap) &&                                          \
                ((a) = vec_grow((a), &(cap), (n) + 1, sizeof *(a)), 1)), \
         &(a)[(n)++])
#define VEC_FIND(i, n, cond) for ((i) = 0; (i) < (n) && !(cond); (i)++)

/* ---------- state (defined in state.c) ----------
 * the current buffer is CB: its text, cursor (the point), modified flag and
 * file name live only in the Buffer. roff/coff are the scroll position of the
 * current window; they follow a buffer switch (see bufs.c). */
#define CB (bufs[curbuf])
extern int roff, coff, sr, sc;
extern int prompting, curkey, prevkey, targc, safe_mode;
extern char msg[512], curfile[512];
extern char** targv;
extern Buf scr;
extern Bind* binds;
extern Prefix* prefixes;
extern int nbinds, nprefixes, capbinds, capprefixes;
extern Buffer* bufs[MAXBUF];
extern int nbufs, curbuf, prevbuf;
extern Cmd* cmds;
extern int capcmds;
extern int ncmds;
extern struct termios orig;
extern int raw_flag;
extern char hint[512];
extern char cand[MAXCAND][256];
extern int ncand;
extern const char* ctext;
extern Span* spans;
extern int nspans, capspans, need_redraw;
extern Watch* watches;
extern Idle* idles;
extern int nwatch, nidle, capwatch, capidle;
extern Win wins[MAXWIN];
extern Node* root;
extern int nwins, curwin, curth;
extern Cell* grid;
extern int gcap;
extern BBind* bbinds;
extern int capbb;
extern int nbb;
extern int markbuf, mky, mkx, shiftmark;
extern int center_cursor, zoomwin;
extern Virt* virts;
extern int nvirts, capvirts;
extern char selnames[MAXSEL][64];
extern int nsel;
extern int undo_off, undo_grp;
/* terminal fds. standalone: tin 0, tout 1. daemon: any number of attached
 * clients (clients[]), all sharing the one session: tin is the client the
 * last key came from (-1 when none), output goes to every client */
extern int tin, tout, daemon_mode, listen_fd;
extern Client clients[MAXCLI];
extern int nclients, clear_all;

/* ---------- internal functions ---------- */
void raw_off(void);
void die(const char* m);
void* xrealloc(void* p, size_t n);
char* sdup(const char* s, int n);
void bput(Buf* a, const char* s, int n);
void bs(Buf* a, const char* s);
void bc(Buf* a, int c);
void setmsg(const char* s);
char* read_all(const char* path);
int read_file(const char* path, Buf* out, int drop_cr);
void clamp_pos(int* y, int* x);
void order_pos(int* y0, int* x0, int* y1, int* x1);
void raw_on(void);
int rdt(void);
int pump(void);
int rd(void);
int read_key(void);
void row_insert(int at, const char* s, int n);
void row_free(int at);
void insert_char(int c);
void insert_bytes(const char* s, int n);
void insert_cp(int cp);
int del_cp(void);
void insert_nl(void);
void del_char(void);
void buf_save(void);
int buf_push(int i);
void buf_pop(int old);
void buf_load(int i);
int buf_find(const char* name);
int buf_new(const char* name);
Node* node_new(Node* par, int win);
void win_init(void);
void layout(Node* n, int y, int x, int h, int w);
void leaves(Node* n, int* out, int* cnt);
void win_activate(int w);
void node_free(Node* n);
int side_win(void);  /* window index of the side panel, -1 if none */
int main_win(void);  /* first window that is not the side panel, -1 if none */
void win_load(int w); /* make window w current without saving the old one */
int same_file(const char* a, const char* b);
void dir_fill(const char* dir);
void refresh(void);
void complete(char* buf, int size,
              void (*gen)(const char*, void (*)(const char*)));
int run_src(const char* src, const char* entry, const char* file);
int run_file(const char* path);

/* utf8.c: text is raw bytes; these treat it as UTF-8 and never fail.
 * an invalid byte is a character of length 1 (cp -1), kept as is. */
#define IS_SELFINS(k) \
        (((k) >= 32 && (k) < 127) || ((k) >= U(0x80) && (k) <= U(0x10FFFF)))
int u8_dec(const char* s, const char* e, int* cp);
int u8_enc(int cp, char* out);
int u8_clen(const char* s, int n); /* length of the char at s (0 if n <= 0) */
int u8_snap(const char* s, int n,
            int x); /* start of the char containing byte x */
int u8_snap_up(const char* s, int n,
               int x);             /* end of the char containing byte x */
int u8_prev(const char* s, int x); /* start of the char ending at x */
int u8_width(int cp);              /* 0, 1, 2 cells; 4 for an invalid byte */
int u8_cellw(const char* s, int n, int j, int col, int* len, int* cp);
int u8_col(const char* s, int n, int x); /* display column of byte x */
int u8_isword(int cp);
int u8_valid(const char* s, int n);
int u8_trunc(const char* s, int cols,
             int* used); /* bytes of s that fit in cols cells */

/* pool.c: worker threads. work() runs off the editor thread and must not touch
 * editor state; done/done2 run on the editor thread. done2 gets ok = 0 when
 * the buffer buf_id was killed meanwhile (buf_id 0: no buffer involved). */
int pool_submit(void (*work)(void*), void* arg, void (*done)(void*),
                void (*done2)(void*, int), int buf_id);
int buf_by_id(int id); /* index or -1 */

/* atomic.c: write a file so a crash, a full disk or a kill never leaves it
 * half written. safe on any thread. 0 = ok, -1 = failed (err filled in) */
int write_atomic(const char* path, const char* data, size_t n, int newmode,
                 char* err, int errsz);
void file_stamp(Buffer* b);  /* remember the file's mtime/size/inode */
int file_changed(Buffer* b); /* 1 if the file on disk is not what was stamped */

/* recover.c: autosave of modified buffers and a last-gasp dump on a crash */
void recover_init(void);
void crash_handlers(void); /* fatal signals: dump, restore tty, die (term.c) */
void recover_tick(void);
void recover_forget(Buffer* b);
void recover_emergency(void);
const char* recover_dir(void);
long mono_ms(void);

/* float.c / screen.c: floating windows. a Float shows a buffer in a box on top
 * of the normal windows; it never takes keys and the cursor stays where it was.
 */
#define MAXFLOAT 8

typedef struct {
        int used, id, buf_id, y, x, h, w, flags, top;
        char title[48];
} Float;

extern Float floats[MAXFLOAT];
extern int cursor_row, cursor_col; /* where the cursor was drawn last */
void floats_draw(void);            /* screen.c */
void floats_on_key(int k);         /* closes the ones that do not stay */
int float_open(const char* buf, int y, int x, int h, int w, int flags);

/* config.c: reload the scripts while the editor runs */
extern int load_errors;     /* script load errors / crashes counted by jit.c */
int config_load_user(void); /* ~/.emc.c; 1 = loaded or absent */
int config_restart(int safe); /* 1 = new config active, 0 = rolled back */
void owners_clear_all(void);  /* guard.c: drop every script registration */
void proc_stop_before(
    int epoch); /* proc.c: stop script children older than epoch */
int proc_next_epoch(void);
void watch_add_core(
    int fd,
    void (*fn)(int)); /* a watch owned by the core, not the running script */

/* guard.c: all calls into script code. 0 = ran, -1 = crashed / hung / script
 * disabled. owner = the script that registered the callback (0 = the core). */
extern int cur_owner;                 /* script whose code is running */
int owner_register(const char* path); /* one id per script file */
int guard_v(int owner, void (*fn)(void));
int guard_i(int owner, void (*fn)(int), int n);
int guard_p(int owner, void (*fn)(void*), void* a);
int guard_pi(int owner, void (*fn)(void*, int), void* a, int n);
int guard_data(int owner, void (*fn)(EdProc*, const char*, int), EdProc* p,
               const char* b, int n);
int guard_exit(int owner, void (*fn)(EdProc*, int), EdProc* p, int st);
int guard_gen(int owner, void (*gen)(const char*, void (*)(const char*)),
              const char* text, void (*add)(const char*));
int guard_active(void);
void guard_jump(int sig);  /* from a signal handler: back to the guard */
void guard_beat(void);     /* the event loop is alive */
void buffers_repair(void); /* clamp cursors, fix rows after a crash */
void proc_stop_owner(int owner);

/* proc.c */
void proc_tick(void);
int proc_active(void); /* 1 while a child runs */

/* undo.c */
void undo_rec(int ins, int y, int x, const char* s, int n);
void undo_begin(int selfinsert);
void undo_reset(void);
void undo_free(Buffer* b);
void undo_saved(int clean);
int undo_run(int redo);

/* daemon.c */
int wr_all(int fd, const char* b, int n);
int sock_connect(void);
int daemon_start(void);
void srv_accept(void);
void detach_client(void); /* the client tin refers to */
void detach_fd(int fd);
void client_resize(int fd, int rows, int cols);
int bcast(const char* b, int n); /* to every client; slow ones are dropped */
void daemon_exit(void);
int client_main(int fd, int nf, char** files);

#endif
