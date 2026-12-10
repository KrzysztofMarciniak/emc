/* config.c - reload the configuration without leaving the editor.
 *   M-x restart-config        reload the default scripts and ~/.emc.c
 *   M-x restart-config-safe   reload the defaults only; ~/.emc.c is skipped,
 *                             so a broken personal config cannot get in the way
 * both are transactions: if the defaults fail to load the previous setup is put
 * back untouched. open buffers, text, windows and undo history are never
 * touched. children of the old scripts (language server, shell) are stopped and
 * start again when needed. */
#include "emc.h"

static void restart(void) {
        ed_config_restart(
            0); /* the core leaves the result on the message line */
}

static void restart_safe(void) { ed_config_restart(1); }

void init(void) {
        ed_defun("restart-config", restart);
        ed_defun("restart-config-safe", restart_safe);
}
