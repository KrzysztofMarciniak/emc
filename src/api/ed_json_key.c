#include "../json.h"

/* key of member i of an object; NULL otherwise */
const char* ed_json_key(EdJson* o, int i) {
        if (!o || o->t != ED_JOBJ || i < 0 || i >= o->n) return NULL;
        return o->k[i];
}
