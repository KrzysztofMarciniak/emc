/* kill.c - kill ring (single slot), mark, region */
#include "emc.h"
#include <stdlib.h>
#include <string.h>

static char *ring;
static int mx, my = -1;

static void put(const char *s, int append)
{
    int n = (int)strlen(s), m = 0;
    if (append && ring) {
        m = (int)strlen(ring);
        ring = realloc(ring, m + n + 1);
    } else {
        free(ring);
        ring = malloc(n + 1);
    }
    memcpy(ring + m, s, n + 1);
}

static void kill_line(void)
{
    int x = ed_x(), y = ed_y();
    const char *l = ed_line(y);
    int app = (ed_prevkey() == C('k'));
    if (l[x]) {
        put(l + x, app);
        ed_delete((int)strlen(l + x));
    } else if (y < ed_lines() - 1) {
        put("\n", app);
        ed_delete(1);
    }
}

static void yank(void)
{
    if (ring) ed_insert(ring);
}

static void setmark(void)
{
    mx = ed_x();
    my = ed_y();
    ed_msg("mark set");
}

static void region(int cut)
{
    int y1 = my, x1 = mx, y2 = ed_y(), x2 = ed_x(), y, t, total = 0, from, to, l, n = 0;
    char *b;
    if (my < 0 || my >= ed_lines()) { ed_msg("no mark"); return; }
    if (y1 > y2 || (y1 == y2 && x1 > x2)) {
        t = y1; y1 = y2; y2 = t;
        t = x1; x1 = x2; x2 = t;
    }
    l = (int)strlen(ed_line(y1));
    if (x1 > l) x1 = l;
    l = (int)strlen(ed_line(y2));
    if (x2 > l) x2 = l;
    for (y = y1; y <= y2; y++) {
        from = (y == y1) ? x1 : 0;
        to = (y == y2) ? x2 : (int)strlen(ed_line(y));
        total += to - from + (y < y2);
    }
    b = malloc(total + 1);
    for (y = y1; y <= y2; y++) {
        from = (y == y1) ? x1 : 0;
        to = (y == y2) ? x2 : (int)strlen(ed_line(y));
        memcpy(b + n, ed_line(y) + from, to - from);
        n += to - from;
        if (y < y2) b[n++] = '\n';
    }
    b[n] = 0;
    put(b, 0);
    free(b);
    if (cut) {
        ed_goto(y1, x1);
        ed_delete(total);
    }
    my = -1;
}

static void cut_region(void) { region(1); }
static void copy_region(void) { region(0); }
static void cancel(void) { my = -1; ed_msg("quit"); }

void init(void)
{
    ed_bind(C('k'), kill_line);
    ed_bind(C('y'), yank);
    ed_bind(C('@'), setmark);
    ed_bind(C('w'), cut_region);
    ed_bind(M('w'), copy_region);
    ed_bind(C('g'), cancel);
    ed_defun("kill-line", kill_line);
    ed_defun("yank", yank);
    ed_defun("set-mark", setmark);
    ed_defun("kill-region", cut_region);
    ed_defun("copy-region", copy_region);
    ed_defun("keyboard-quit", cancel);
}
