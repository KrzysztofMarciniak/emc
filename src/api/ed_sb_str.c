#include "../json.h"

/* the text so far, "" when empty; valid until the next append */
const char *ed_sb_str(EdSb *s)
{
    return (s && s->b.b) ? s->b.b : "";
}
