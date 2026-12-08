#include "core.h"

/* directory where emc keeps recovery files of modified buffers
 * ($XDG_STATE_HOME/emc/recover); "" if it could not be created */
const char *ed_state_dir(void)
{
    return recover_dir();
}
