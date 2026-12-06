#include "core.h"

/* open a file in a buffer (reusing one that already has it).
 * a directory opens a buffer listing its filenames, one per line. */
int ed_find_file(const char *in)
{
    char full[512], name[64], real[4096], tmp[4096];
    const char *f = in, *base, *h, *bf;
    struct stat st;
    FILE *fp;
    Buf b;
    int c, i, n;

    if (in[0] == '~' && (in[1] == '/' || !in[1]) && (h = getenv("HOME")) != NULL) {
        snprintf(full, sizeof full, "%s%s", h, in + 1);
        f = full;
    }
    if (stat(f, &st) == 0 && S_ISDIR(st.st_mode)) {
        if (!realpath(f, real)) { setmsg("cannot open directory"); return 0; }
        n = (int)strlen(real);
        if (n > 1) { real[n++] = '/'; real[n] = 0; }
        if (n >= (int)sizeof fname) { setmsg("path too long"); return 0; }
        for (i = 0; i < nbufs; i++) {
            bf = (i == curbuf) ? fname : bufs[i]->fname;
            if (!strcmp(bf, real)) break;
        }
        if (i < nbufs) {
            ed_buf_switch(bufs[i]->name);
        } else {
            strcpy(tmp, real);
            if (n > 1) tmp[n - 1] = 0;
            base = strrchr(tmp, '/');
            base = base ? base + 1 : tmp;
            snprintf(name, sizeof name, "%.60s/", base);
            if (n == 1) strcpy(name, "/");
            for (i = 2; buf_find(name) >= 0; i++) snprintf(name, sizeof name, "%.50s/<%d>", base, i);
            if (!ed_buf_switch(name)) return 0;
            ed_setfile(real);
        }
        dir_fill(real);
        return 1;
    }
    for (i = 0; i < nbufs; i++) {
        bf = (i == curbuf) ? fname : bufs[i]->fname;
        if (bf[0] && same_file(bf, f)) { ed_buf_switch(bufs[i]->name); return 1; }
    }
    base = strrchr(f, '/');
    base = base ? base + 1 : f;
    snprintf(name, sizeof name, "%.60s", base);
    for (i = 2; buf_find(name) >= 0; i++) snprintf(name, sizeof name, "%.50s<%d>", base, i);
    if (!ed_buf_switch(name)) return 0;
    ed_setfile(f);
    fp = fopen(f, "rb");
    if (!fp) { setmsg("(new file)"); return 0; }
    b.b = NULL; b.n = 0; b.cap = 0;
    while ((c = fgetc(fp)) != EOF)
        if (c != '\r') bc(&b, c);
    fclose(fp);
    if (b.n && b.b[b.n - 1] == '\n') b.n--;
    bc(&b, 0);
    undo_off++;
    ed_insert(b.b);
    undo_off--;
    free(b.b);
    ed_goto(0, 0);
    dirty = 0;
    undo_reset();
    return 1;
}
