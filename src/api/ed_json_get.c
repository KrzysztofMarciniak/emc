#include "../json.h"

/* member of an object (the last one if a key repeats); NULL if missing */
EdJson* ed_json_get(EdJson* o, const char* key) {
        int i;
        if (!o || o->t != ED_JOBJ || !key) return NULL;
        for (i = o->n - 1; i >= 0; i--)
                if (!strcmp(o->k[i], key)) return o->v[i];
        return NULL;
}
