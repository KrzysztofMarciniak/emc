#include "core.h"

const char* ed_buf_file(int i) {
        if (i < 0 || i >= nbufs) return "";
        return i == curbuf ? CB->fname : bufs[i]->fname;
}
