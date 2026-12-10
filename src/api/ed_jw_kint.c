#include "../json.h"

void ed_jw_kint(EdJw* w, const char* k, long n) {
        ed_jw_key(w, k);
        ed_jw_int(w, n);
}
