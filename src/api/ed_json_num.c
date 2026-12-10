#include "../json.h"

double ed_json_num(EdJson* j, double def) {
        return (j && j->t == ED_JNUM) ? j->num : def;
}
