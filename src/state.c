/* state.c - global editor state. see core.h for what each one is. */
#include "core.h"

Row *rows;
int nrows, cx, cy, roff, coff, sr = 24, sc = 80;
int dirty, prompting, curkey, prevkey, targc;
char fname[256], msg[512], curfile[512];
char **targv;
Buf scr;
Bind binds[256];
Prefix prefixes[8];
int nbinds, nprefixes;
Buffer *bufs[MAXBUF];
int nbufs, curbuf = -1, prevbuf = -1;
Cmd cmds[MAXCMD];
int ncmds;
struct termios orig;
int raw_flag;
char hint[512];
char cand[MAXCAND][256];
int ncand;
const char *ctext;
Span *spans;
int nspans, capspans, modcount, need_redraw;
Watch watches[8];
void (*idles[8])(void);
int nwatch, nidle;
Win wins[MAXWIN];
Node *root;
int nwins, curwin, curth = 22;
Cell *grid;
int gcap;
BBind bbinds[MAXBB];
int nbb;
int markbuf = -1, mky = -1, mkx, shiftmark;
int centermode, zoomwin = -1;
