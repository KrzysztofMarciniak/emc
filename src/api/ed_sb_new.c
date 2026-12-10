#include "../json.h"

EdSb* ed_sb_new(void) {
        EdSb* s = (EdSb*)xrealloc(NULL, sizeof *s);
        memset(s, 0, sizeof *s);
        return s;
}
