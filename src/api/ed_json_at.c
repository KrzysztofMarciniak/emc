#include "../json.h"

/* element i of an array or member i of an object; NULL out of range */
EdJson* ed_json_at(EdJson* a, int i) {
        if (!a || (a->t != ED_JARR && a->t != ED_JOBJ) || i < 0 || i >= a->n)
                return NULL;
        return a->v[i];
}
