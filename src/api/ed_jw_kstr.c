#include "../json.h"

void ed_jw_kstr(EdJw* w, const char* k, const char* s) {
        ed_jw_key(w, k);
        ed_jw_str(w, s);
}
