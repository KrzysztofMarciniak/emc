#include "core.h"

/* 1 for letters, digits, '_' and non-ASCII letters; 0 for punctuation, symbols, spaces */
int ed_is_word(int cp)
{
    return u8_isword(cp);
}
