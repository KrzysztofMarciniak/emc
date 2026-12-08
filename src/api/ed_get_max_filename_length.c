#include "core.h"

/* size of a file-name array, NUL included (what ed_file/ed_setfile hold) */
int ed_get_max_filename_length(void)
{
    return (int)sizeof CB->fname;
}
