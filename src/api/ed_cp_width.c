#include "core.h"

/* cells a character takes on screen: 0 combining, 1, 2 wide; control
 * characters (^X) 2, an invalid byte (cp -1) 4 */
int ed_cp_width(int cp)
{
    return u8_width(cp);
}
