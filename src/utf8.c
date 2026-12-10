/* utf8.c - UTF-8 helpers. rows are raw bytes; nothing here converts or
 * rejects text. decoding is strict (no overlong forms, no surrogates, max
 * U+10FFFF); a byte that does not start a valid sequence is one character
 * of length 1 with cp = -1, so any file round-trips unchanged. */
#include "core.h"

typedef struct {
        unsigned lo, hi;
} Range;

/* zero width: combining marks and format characters (approximate) */
static const Range zero_w[] = {
    {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD},  {0x05BF, 0x05BF},
    {0x05C1, 0x05C2}, {0x05C4, 0x05C5}, {0x05C7, 0x05C7},  {0x0610, 0x061A},
    {0x064B, 0x065F}, {0x0670, 0x0670}, {0x06D6, 0x06DC},  {0x06DF, 0x06E4},
    {0x06E7, 0x06E8}, {0x06EA, 0x06ED}, {0x0E31, 0x0E31},  {0x0E34, 0x0E3A},
    {0x0E47, 0x0E4E}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF},  {0x200B, 0x200F},
    {0x202A, 0x202E}, {0x2060, 0x2064}, {0x20D0, 0x20FF},  {0xFE00, 0xFE0F},
    {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0xE0100, 0xE01EF}};

/* two cells: East Asian wide / fullwidth and emoji presentation */
static const Range wide_w[] = {
    {0x1100, 0x115F},   {0x231A, 0x231B},   {0x2329, 0x232A},
    {0x23E9, 0x23EC},   {0x2614, 0x2615},   {0x2648, 0x2653},
    {0x267F, 0x267F},   {0x2693, 0x2693},   {0x26A1, 0x26A1},
    {0x26AA, 0x26AB},   {0x26BD, 0x26BE},   {0x26C4, 0x26C5},
    {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},
    {0x26F2, 0x26F3},   {0x26F5, 0x26F5},   {0x26FA, 0x26FA},
    {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},
    {0x2728, 0x2728},   {0x274C, 0x274C},   {0x274E, 0x274E},
    {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},
    {0x27B0, 0x27B0},   {0x27BF, 0x27BF},   {0x2B1B, 0x2B1C},
    {0x2B50, 0x2B50},   {0x2B55, 0x2B55},   {0x2E80, 0x303E},
    {0x3041, 0x33FF},   {0x3400, 0x4DBF},   {0x4E00, 0xA4CF},
    {0xA960, 0xA97F},   {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},
    {0xFE30, 0xFE6F},   {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},
    {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F900, 0x1F9FF},
    {0x1FA70, 0x1FAFF}, {0x20000, 0x3FFFD}};

static int in_table(const Range* t, int n, unsigned cp) {
        int lo = 0, hi = n - 1, mid;
        while (lo <= hi) {
                mid = (lo + hi) / 2;
                if (cp < t[mid].lo)
                        hi = mid - 1;
                else if (cp > t[mid].hi)
                        lo = mid + 1;
                else
                        return 1;
        }
        return 0;
}

/* decode one character at s, e = end of the text. returns its length (0 if
 * s == e). cp = code point, or -1 for an invalid byte (length 1). */
int u8_dec(const char* s, const char* e, int* cp) {
        const unsigned char* p = (const unsigned char*)s;
        int n                  = (int)(e - s), c, l, i, v;

        if (n <= 0) {
                *cp = -1;
                return 0;
        }
        c = p[0];
        if (c < 0x80) {
                *cp = c;
                return 1;
        }
        *cp = -1;
        if (c < 0xC2 || c > 0xF4) return 1;
        l = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (n < l) return 1;
        v = c & (l == 2 ? 0x1F : l == 3 ? 0x0F : 0x07);
        for (i = 1; i < l; i++) {
                if ((p[i] & 0xC0) != 0x80) return 1;
                v = (v << 6) | (p[i] & 0x3F);
        }
        if ((l == 3 && v < 0x800) || (l == 4 && v < 0x10000)) return 1;
        if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return 1;
        *cp = v;
        return l;
}

/* encode cp into out (4 bytes). returns the length, 0 if cp is not a scalar
 * value */
int u8_enc(int cp, char* out) {
        if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
        if (cp < 0x80) {
                out[0] = (char)cp;
                return 1;
        }
        if (cp < 0x800) {
                out[0] = (char)(0xC0 | (cp >> 6));
                out[1] = (char)(0x80 | (cp & 63));
                return 2;
        }
        if (cp < 0x10000) {
                out[0] = (char)(0xE0 | (cp >> 12));
                out[1] = (char)(0x80 | ((cp >> 6) & 63));
                out[2] = (char)(0x80 | (cp & 63));
                return 3;
        }
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 63));
        out[2] = (char)(0x80 | ((cp >> 6) & 63));
        out[3] = (char)(0x80 | (cp & 63));
        return 4;
}

int u8_clen(const char* s, int n) {
        int cp;
        return u8_dec(s, s + n, &cp);
}

/* if byte x lies inside a valid multi-byte character, return where that
 * character starts; otherwise x. s has n bytes. */
int u8_snap(const char* s, int n, int x) {
        int i, l, cp;
        if (x <= 0 || x >= n) return x < 0 ? 0 : x;
        for (i = x - 1; i >= 0 && i >= x - 3; i--) {
                if (((unsigned char)s[i] & 0xC0) == 0x80) continue;
                l = u8_dec(s + i, s + n, &cp);
                if (cp >= 0 && i + l > x) return i;
                break;
        }
        return x;
}

int u8_snap_up(const char* s, int n, int x) {
        int i = u8_snap(s, n, x);
        if (i < x) i += u8_clen(s + i, n - i);
        return i;
}

/* start of the character that ends at byte x (x is a boundary) */
int u8_prev(const char* s, int x) {
        int i, l, cp;
        if (x <= 0) return 0;
        i = x - 1;
        while (i > 0 && x - i < 4 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
        l = u8_dec(s + i, s + x, &cp);
        if (cp >= 0 && i + l == x) return i;
        return x - 1;
}

/* cells taken by a character. control characters are drawn as ^X (2),
 * an invalid byte as \xNN (4), a C1 control as '?' (1). tab is up to the
 * caller. */
int u8_width(int cp) {
        if (cp < 0) return 4;
        if (cp < 32 || cp == 127) return 2;
        if (cp < 0x300) return 1;
        if (in_table(zero_w, (int)(sizeof zero_w / sizeof zero_w[0]),
                     (unsigned)cp))
                return 0;
        if (cp >= 0x1100 &&
            in_table(wide_w, (int)(sizeof wide_w / sizeof wide_w[0]),
                     (unsigned)cp))
                return 2;
        return 1;
}

/* width of the character at byte j when it starts at screen column col
 * (tabs go to the next multiple of 8). *len = its byte length, *cp = code point
 */
int u8_cellw(const char* s, int n, int j, int col, int* len, int* cp) {
        *len = u8_dec(s + j, s + n, cp);
        if (*cp == '\t') return 8 - (col % 8);
        return u8_width(*cp);
}

int u8_col(const char* s, int n, int x) {
        int j = 0, col = 0, l, cp;
        if (x > n) x = n;
        while (j < x) {
                col += u8_cellw(s, n, j, col, &l, &cp);
                j += l;
        }
        return col;
}

/* letters, digits, '_' and non-ASCII letters; not punctuation, symbols, spaces
 */
int u8_isword(int cp) {
        if (cp < 0) return 0;
        if (cp < 0x80)
                return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') ||
                       (cp >= 'A' && cp <= 'Z') || cp == '_';
        if (cp < 0xC0) return cp == 0xAA || cp == 0xB5 || cp == 0xBA;
        if (cp == 0xD7 || cp == 0xF7) return 0;
        if (cp >= 0x2000 && cp <= 0x2BFF)
                return 0; /* punctuation, arrows, math, symbols */
        if (cp >= 0x3000 && cp <= 0x303F) return 0; /* CJK punctuation */
        if (cp >= 0xFE30 && cp <= 0xFE6F) return 0;
        if (cp >= 0x1F000 && cp <= 0x1FAFF) return 0; /* emoji */
        return u8_width(cp) != 0; /* combining marks follow their base */
}

int u8_valid(const char* s, int n) {
        int cp, l;
        const char* e;
        if (n < 0) n = (int)strlen(s);
        e = s + n;
        while (s < e) {
                l = u8_dec(s, e, &cp);
                if (cp < 0) return 0;
                s += l;
        }
        return 1;
}

/* how many bytes of s fit in cols cells; *used = the cells they take */
int u8_trunc(const char* s, int cols, int* used) {
        int j = 0, col = 0, l, cp, w, n = (int)strlen(s);
        while (j < n) {
                w = u8_cellw(s, n, j, col, &l, &cp);
                if (col + w > cols) break;
                col += w;
                j += l;
        }
        if (used) *used = col;
        return j;
}
