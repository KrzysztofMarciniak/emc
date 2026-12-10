#include "../json.h"

int ed_json_bool(EdJson* j, int def) {
        return (j && j->t == ED_JBOOL) ? (int)j->i : def;
}
