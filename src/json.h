/* json.h - internal types for the ed_json_* / ed_jw_* / ed_sb_* API. */
#ifndef JSON_H
#define JSON_H
#include "core.h"

#define JMAXDEPTH 64
#define JMAXBYTES (16L * 1024 * 1024)
#define JMAXNODES 2000000L

typedef struct JChunk JChunk;
struct JChunk { JChunk *next; size_t used, cap; };

/* parsed value. all of a tree lives in one arena owned by the root */
struct EdJson {
    int t;                      /* ED_JNULL .. ED_JOBJ */
    int root, isint;
    long i;
    double num;
    const char *s;              /* string value */
    int n;                      /* array / object length */
    struct EdJson **v;
    const char **k;
    JChunk *arena;              /* root only */
};

struct EdSb { Buf b; };

struct EdJw {
    Buf b;
    int depth, err;
    char ctx[JMAXDEPTH];        /* 'o' or 'a' per level */
    int cnt[JMAXDEPTH];         /* values written in that level */
    int key;                    /* a key was just written: the next value follows it */
};

EdJson *json_parse_buf(const char *s, size_t n, char *err, int errsz);
void json_value(EdJw *w);       /* comma / key bookkeeping before any value */
void json_quote(Buf *b, const char *s);
#endif
