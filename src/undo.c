/* undo.c - per-buffer undo/redo. text.c reports every primitive edit
 * (insert char, newline, delete char) through undo_rec(); edits made by
 * one command (one key, one watcher, one idle hook) share a group and
 * are undone together. up to 20 self-inserted chars in a row are one group. */
#include "core.h"

#define UNDO_MAX (8L * 1024 * 1024) /* bytes of text kept per buffer */
#define TYPE_RUN 20

static int prev_self, run, ubuf = -1, ucy, ucx;

static Undo* ucur(void) {
        Buffer* b = bufs[curbuf];
        if (!b->undo) {
                b->undo = (Undo*)xrealloc(NULL, sizeof *b->undo);
                memset(b->undo, 0, sizeof *b->undo);
        }
        return b->undo;
}

static void st_clear(UStack* k) {
        int i;
        for (i = 0; i < k->n; i++) free(k->r[i].s);
        k->n = 0;
}

static void st_push(UStack* k, const URec* r) {
        if (k->n == k->cap) {
                k->cap = k->cap ? k->cap * 2 : 64;
                k->r   = (URec*)xrealloc(k->r, sizeof(URec) * (size_t)k->cap);
        }
        k->r[k->n++] = *r;
}

static void endpos(URec* r) {
        int i, y = r->y, x = r->x;
        for (i = 0; i < r->n; i++) {
                if (r->s[i] == '\n') {
                        y++;
                        x = 0;
                } else
                        x++;
        }
        r->ey = y;
        r->ex = x;
}

/* call before running a command. selfinsert: it is a plain typed char. */
void undo_begin(int selfinsert) {
        if (selfinsert && prev_self && run < TYPE_RUN && ubuf == curbuf) {
                run++;
        } else {
                undo_grp++;
                run  = 1;
                ubuf = curbuf;
                ucy  = CB->cy;
                ucx  = CB->cx;
        }
        prev_self = selfinsert;
}

static void trim(Undo* u) {
        int d  = 0, g;
        long b = u->bytes;
        if (u->bytes <= UNDO_MAX) return;
        while (d < u->u.n && b > UNDO_MAX / 4 * 3) {
                g = u->u.r[d].grp;
                while (d < u->u.n && u->u.r[d].grp == g) {
                        b -= u->u.r[d].n;
                        free(u->u.r[d].s);
                        d++;
                }
        }
        memmove(u->u.r, u->u.r + d, sizeof(URec) * (size_t)(u->u.n - d));
        u->u.n -= d;
        u->bytes = b;
        if (u->saved >= 0) u->saved = u->saved >= d ? u->saved - d : -1;
}

void undo_rec(int ins, int y, int x, const char* s, int n) {
        Undo* u;
        URec *t, r;

        if (undo_off || curbuf < 0 || n <= 0) return;
        u = ucur();
        st_clear(&u->re);
        if (u->saved > u->u.n)
                u->saved = -1; /* diverged from the saved state */
        if (u->u.n) {
                t = &u->u.r[u->u.n - 1];
                if (t->grp == undo_grp && t->ins == ins) {
                        if (ins && t->ey == y && t->ex == x) { /* typing on */
                                t->s =
                                    (char*)xrealloc(t->s, (size_t)(t->n + n));
                                memcpy(t->s + t->n, s, (size_t)n);
                                t->n += n;
                                endpos(t);
                                u->bytes += n;
                                trim(u);
                                return;
                        }
                        if (!ins && t->y == y &&
                            t->x == x) { /* delete forward on */
                                t->s =
                                    (char*)xrealloc(t->s, (size_t)(t->n + n));
                                memcpy(t->s + t->n, s, (size_t)n);
                                t->n += n;
                                u->bytes += n;
                                trim(u);
                                return;
                        }
                }
        }
        r.y   = y;
        r.x   = x;
        r.ins = ins;
        r.n   = n;
        r.grp = undo_grp;
        r.s   = sdup(s, n);
        r.cy  = (ubuf == curbuf) ? ucy : y;
        r.cx  = (ubuf == curbuf) ? ucx : x;
        endpos(&r);
        st_push(&u->u, &r);
        u->bytes += n;
        trim(u);
}

/* forget history of the current buffer (after loading / replacing it) */
void undo_reset(void) {
        Undo* u;
        if (curbuf < 0) return;
        u = ucur();
        st_clear(&u->u);
        st_clear(&u->re);
        u->bytes = 0;
        u->saved = 0;
}

void undo_free(Buffer* b) {
        if (!b->undo) return;
        st_clear(&b->undo->u);
        st_clear(&b->undo->re);
        free(b->undo->u.r);
        free(b->undo->re.r);
        free(b->undo);
        b->undo = NULL;
}

/* buffer is now saved (clean) or marked modified */
void undo_saved(int clean) {
        Undo* u;
        if (curbuf < 0) return;
        u        = ucur();
        u->saved = clean ? u->u.n : -1;
}

static void del_at(int y, int x, int n) {
        CB->cy = y;
        CB->cx = x;
        while (n-- > 0) del_char();
}

static void ins_at(int y, int x, const char* s, int n) {
        char* t = sdup(s, n);
        CB->cy  = y;
        CB->cx  = x;
        ed_insert(t);
        free(t);
}

/* undo (redo=0) or redo (redo=1) one group. returns 1 if something happened */
int undo_run(int redo) {
        Undo* u;
        UStack *from, *to;
        URec r;
        int g, ny = CB->cy, nx = CB->cx;

        if (curbuf < 0) return 0;
        u    = ucur();
        from = redo ? &u->re : &u->u;
        to   = redo ? &u->u : &u->re;
        if (!from->n) {
                setmsg(redo ? "nothing to redo" : "no further undo");
                return 0;
        }
        g = from->r[from->n - 1].grp;
        undo_off++;
        while (from->n && from->r[from->n - 1].grp == g) {
                r = from->r[from->n - 1];
                if (r.y < 0 || r.y >= CB->nrows || r.x < 0 ||
                    r.x > CB->rows[r.y].n) {
                        undo_off--;
                        undo_reset(); /* text changed behind our back */
                        setmsg(
                            "undo: buffer changed outside undo, history "
                            "dropped");
                        return 0;
                }
                from->n--;
                if (r.ins == !redo)
                        del_at(r.y, r.x,
                               r.n); /* undo an insert / redo a delete */
                else
                        ins_at(r.y, r.x, r.s,
                               r.n); /* undo a delete / redo an insert */
                ny = redo ? (r.ins ? r.ey : r.y) : r.cy;
                nx = redo ? (r.ins ? r.ex : r.x) : r.cx;
                st_push(to, &r);
        }
        undo_off--;
        CB->cy = ny;
        CB->cx = nx;
        clamp_pos(&CB->cy, &CB->cx);
        CB->dirty = (u->u.n != u->saved);
        CB->modcount++;
        need_redraw = 1;
        prev_self   = 0;
        setmsg(redo ? "redo" : "undo");
        return 1;
}
