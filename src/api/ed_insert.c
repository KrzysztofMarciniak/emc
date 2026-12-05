#include "core.h"

void ed_insert(const char *s)
{
    for (; *s; s++) {
        if (*s == '\n') insert_nl();
        else insert_char((unsigned char)*s);
    }
}
