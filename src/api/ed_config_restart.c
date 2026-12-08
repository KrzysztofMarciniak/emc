#include "core.h"

/* reload the default scripts and ~/.emc.c (safe: defaults only). 1 = the new
 * configuration is active, 0 = it failed and the old one was put back. */
int ed_config_restart(int safe)
{
    return config_restart(safe);
}
