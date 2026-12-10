#include "core.h"

void ed_setfile(const char* f) {
        strncpy(CB->fname, f, sizeof CB->fname - 1);
        CB->fname[sizeof CB->fname - 1] = 0;
}
