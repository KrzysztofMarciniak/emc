#include "../json.h"

/* "choices.0.delta.content": object keys and array indexes separated by dots.
 * NULL if any step is missing. keys that contain a dot cannot be reached this
 * way. */
EdJson* ed_json_path(EdJson* j, const char* path) {
        char seg[128];
        int n, idx, k;
        const char* p = path;

        while (j && p && *p) {
                for (n = 0; p[n] && p[n] != '.'; n++);
                if (n >= (int)sizeof seg) return NULL;
                memcpy(seg, p, (size_t)n);
                seg[n] = 0;
                if (j->t == ED_JARR) {
                        for (idx = 0, k = 0; seg[k]; k++) {
                                if (seg[k] < '0' || seg[k] > '9' ||
                                    idx > 100000000)
                                        return NULL;
                                idx = idx * 10 + (seg[k] - '0');
                        }
                        if (!n) return NULL;
                        j = ed_json_at(j, idx);
                } else
                        j = ed_json_get(j, seg);
                p += n;
                if (*p == '.') p++;
        }
        return j;
}
