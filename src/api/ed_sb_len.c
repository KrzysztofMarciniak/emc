#include "../json.h"

int ed_sb_len(EdSb *s)
{
    return s ? s->b.n : 0;
}
