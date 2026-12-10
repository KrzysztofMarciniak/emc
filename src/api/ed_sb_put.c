#include "../json.h"

/* append n bytes; the text stays NUL terminated */
void ed_sb_put(EdSb* s, const char* p, int n) {
        if (!s || n <= 0) return;
        bput(&s->b, p, n);
        bput(&s->b, "", 1);
        s->b.n--;
}
