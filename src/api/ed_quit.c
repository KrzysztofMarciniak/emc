#include "core.h"

/* standalone: exit. daemon: detach the client, session keeps running */
void ed_quit(void) {
        if (daemon_mode)
                detach_client();
        else
                exit(0);
}
