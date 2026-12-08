#include "../json.h"

int ed_json_type(EdJson *j)
{
    return j ? j->t : -1;
}
