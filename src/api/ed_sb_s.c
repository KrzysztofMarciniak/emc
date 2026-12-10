#include "../json.h"

void ed_sb_s(EdSb* s, const char* p) {
        if (p) ed_sb_put(s, p, (int)strlen(p));
}
