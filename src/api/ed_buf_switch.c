#include "core.h"

int ed_buf_switch(const char* name) {
        int i = buf_new(name);
        if (i < 0) {
                setmsg("too many buffers");
                return 0;
        }
        if (i == curbuf) return 1;
        if (root && wins[curwin].node->fix) { /* never replace the panel */
                win_activate(main_win());
                if (i == curbuf) return 1;
        }
        buf_save();
        prevbuf = curbuf;
        buf_load(i);
        if (root) wins[curwin].buf = curbuf;
        need_redraw = 1;
        return 1;
}
