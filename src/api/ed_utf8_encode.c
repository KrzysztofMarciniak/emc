#include "core.h"

/* write cp as UTF-8 into out[4]; returns the length, 0 if cp is not a valid code point */
int ed_utf8_encode(int cp, char *out)
{
    return u8_enc(cp, out);
}
