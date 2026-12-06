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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <termios.h>
#include <dirent.h>
#include <poll.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "../scripts/emc.h"

#ifndef EMC_DIR
#define EMC_DIR "/usr/local/share/emc"
#endif

typedef struct { char *s; int n; } Row;
typedef struct { char *b; int n, cap; } Buf;
typedef struct { int key; void (*fn)(void); } Bind;
typedef struct { int key, base; } Prefix;
/* undo record: text s (n bytes) was inserted (ins=1) or deleted (ins=0)
 * at line y, byte x. ey/ex = end of the inserted text (for merging).
 * cy/cx = cursor before the command that made it. grp = command id. */
typedef struct { int y, x, ey, ex, ins, n, grp, cy, cx; char *s; } URec;
typedef struct { URec *r; int n, cap; } UStack;
typedef struct { UStack u, re; int saved; long bytes; } Undo;
typedef struct {
    char name[64], fname[256];
    Row *rows;
    int nrows, cx, cy, roff, coff, dirty, modcount, ctext_w;
    Undo *undo;
} Buffer;
typedef struct { char name[48]; void (*fn)(void); } Cmd;
typedef struct { int buf, tag, y, x0, x1; char sgr[16]; } Span;
typedef struct { int buf, tag, y, x; char *text; char sgr[16]; } Virt;
typedef struct { int fd; void (*fn)(int); } Watch;
typedef struct Node Node;
struct Node { Node *a, *b, *par; int vert, win, y, x, h, w; };
typedef struct { int used, buf, cx, cy, roff, coff; Node *node; } Win;
typedef struct { unsigned char ch; short sp; } Cell;
typedef struct { char buf[64]; int key; void (*fn)(void); } BBind;

#define MAXBUF 64
#define MAXCMD 512
#define MAXCAND 256
#define MAXSPAN 4096
#define MAXWIN 16
#define MAXBB 64
#define MAXVIRT 4096
#define MAXSEL 32
#define VIRTSP 100                      /* cell.sp <= -VIRTSP: virt index -sp-VIRTSP */
#define MAXPATH 4096
#define SELKEY 3000                     /* shifted arrows: SELKEY + plain key */

/* ---------- state (defined in state.c) ----------
 * rows/nrows/cx/cy/roff/coff/dirty/modcount/fname are the working copy of
 * the current buffer (see bufs.c). */
extern Row *rows;
extern int nrows, cx, cy, roff, coff, sr, sc;
extern int dirty, prompting, curkey, prevkey, targc;
extern char fname[256], msg[512], curfile[512];
extern char **targv;
extern Buf scr;
extern Bind binds[256];
extern Prefix prefixes[8];
extern int nbinds, nprefixes;
extern Buffer *bufs[MAXBUF];
extern int nbufs, curbuf, prevbuf;
extern Cmd cmds[MAXCMD];
extern int ncmds;
extern struct termios orig;
extern int raw_flag;
extern char hint[512];
extern char cand[MAXCAND][256];
extern int ncand;
extern const char *ctext;
extern Span *spans;
extern int nspans, capspans, modcount, need_redraw;
extern Watch watches[8];
extern void (*idles[8])(void);
extern int nwatch, nidle;
extern Win wins[MAXWIN];
extern Node *root;
extern int nwins, curwin, curth;
extern Cell *grid;
extern int gcap;
extern BBind bbinds[MAXBB];
extern int nbb;
extern int markbuf, mky, mkx, shiftmark;
extern int center_cursor, zoomwin;
extern Virt *virts;
extern int nvirts, capvirts;
extern char selnames[MAXSEL][64];
extern int nsel;
extern int undo_off, undo_grp;
/* terminal fds: 0/1 standalone, the client socket in daemon mode, -1 when
 * no client is attached */
extern int tin, tout, daemon_mode, listen_fd, client_fd;

/* ---------- internal functions ---------- */
void raw_off(void);
void die(const char *m);
void *xrealloc(void *p, size_t n);
char *sdup(const char *s, int n);
void bput(Buf *a, const char *s, int n);
void bs(Buf *a, const char *s);
void bc(Buf *a, int c);
void setmsg(const char *s);
char *read_all(const char *path);
void clamp_pos(int *y, int *x);
void order_pos(int *y0, int *x0, int *y1, int *x1);
void raw_on(void);
int rdt(void);
int pump(void);
int rd(void);
int read_key(void);
void row_insert(int at, const char *s, int n);
void row_free(int at);
void insert_char(int c);
void insert_nl(void);
void del_char(void);
void buf_save(void);
void buf_load(int i);
int buf_find(const char *name);
int buf_new(const char *name);
Node *node_new(Node *par, int win);
void win_init(void);
void layout(Node *n, int y, int x, int h, int w);
void leaves(Node *n, int *out, int *cnt);
void win_activate(int w);
void node_free(Node *n);
int same_file(const char *a, const char *b);
void dir_fill(const char *dir);
void refresh(void);
void complete(char *buf, int size,
              void (*gen)(const char *, void (*)(const char *)));
int run_src(const char *src, const char *entry, const char *file);
int run_file(const char *path);

/* undo.c */
void undo_rec(int ins, int y, int x, const char *s, int n);
void undo_begin(int selfinsert);
void undo_reset(void);
void undo_free(Buffer *b);
void undo_saved(int clean);
int undo_run(int redo);

/* daemon.c */
int wr_all(int fd, const char *b, int n);
int sock_connect(void);
int daemon_start(void);
void srv_accept(void);
void detach_client(void);
void daemon_exit(void);
int client_main(int fd, int nf, char **files);

#endif
