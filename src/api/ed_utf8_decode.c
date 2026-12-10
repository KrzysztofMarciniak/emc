#include "core.h"

/* decode the character at s (NUL terminated). returns its length, 0 at the
 * end of the string; *cp = code point, -1 for an invalid byte (length 1) */
int ed_utf8_decode(const char* s, int* cp) {
        int n;
        for (n = 0; n < 4 && s[n]; n++);
        return u8_dec(s, s + n, cp);
}
