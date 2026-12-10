#include "../json.h"

/* length of an array or object, string length in bytes, 0 for anything else */
int ed_json_len(EdJson* j) {
        return (j && (j->t == ED_JARR || j->t == ED_JOBJ || j->t == ED_JSTR))
                   ? j->n
                   : 0;
}
