#include "core.h"

/* show a buffer in a fixed-width column spanning the full height, on the
 * left (right = 0) or right. replaces an existing side panel. focus stays */
int ed_side_open(const char* name, int right, int width) {
        int i, k;
        Node *s, *m;
        ed_side_close();
        i = buf_new(name);
        if (i < 0) return 0;
        win_init();
        zoomwin = -1;
        for (k = 0; k < MAXWIN && wins[k].used; k++);
        if (k == MAXWIN) return 0;
        if (width < 10) width = 10;
        memset(&wins[k], 0, sizeof wins[k]);
        wins[k].used = 1;
        wins[k].buf  = i;
        m            = root;
        s            = node_new(NULL, k);
        s->fix       = width;
        root         = node_new(NULL, -1);
        root->vert   = 1;
        root->a      = right ? m : s;
        root->b      = right ? s : m;
        m->par = s->par = root;
        wins[k].node    = s;
        nwins++;
        need_redraw = 1;
        return 1;
}
