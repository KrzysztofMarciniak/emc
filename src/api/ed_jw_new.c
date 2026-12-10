#include "../json.h"

EdJw* ed_jw_new(void) {
        EdJw* w = (EdJw*)xrealloc(NULL, sizeof *w);
        memset(w, 0, sizeof *w);
        return w;
}
