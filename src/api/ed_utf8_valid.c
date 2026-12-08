#include "core.h"

/* 1 if the n bytes (n < 0: up to the NUL) are valid UTF-8 */
int ed_utf8_valid(const char *s, int n)
{
    return u8_valid(s, n);
}
