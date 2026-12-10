#include "../json.h"

long ed_json_int(EdJson* j, long def) {
        return (j && j->t == ED_JNUM) ? j->i : def;
}
