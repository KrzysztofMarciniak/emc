#include "../json.h"

/* the string value, def if j is NULL or not a string */
const char* ed_json_str(EdJson* j, const char* def) {
        return (j && j->t == ED_JSTR) ? j->s : def;
}
