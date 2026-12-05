#include "core.h"

/* size of a buffer-name array, NUL included (longer names are truncated) */
int ed_get_max_buffer_length_name(void)
{
    return (int)sizeof bufs[0]->name;
}
