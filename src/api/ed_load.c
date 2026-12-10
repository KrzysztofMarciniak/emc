#include "core.h"

/* name without '/' is looked up in EMC_DIR first, then as given */
int ed_load(const char* name) {
        char p[512];
        int r;
        const char* d = getenv("EMC_DIR");
        if (!strchr(name, '/')) {
                snprintf(p, sizeof p, "%s/%s", d ? d : EMC_DIR, name);
                r = run_file(p);
                if (r >= 0) return r;
        }
        r = run_file(name);
        if (r >= 0) return r;
        snprintf(msg, sizeof msg, "cannot read %s", name);
        return 0;
}
