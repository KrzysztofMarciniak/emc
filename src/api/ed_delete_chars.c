#include "core.h"

void ed_delete_chars(int n)
{
    while (n-- > 0 && del_cp() > 0)
        ;
}
