#include "core.h"

/* the text now on the message line ("" if none): a script that wants to show
 * something only when nothing else is shown can check this first */
const char *ed_msg_text(void)
{
    return msg;
}
