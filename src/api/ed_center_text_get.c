#include "core.h"

int ed_center_text_get(void) { return curbuf >= 0 ? bufs[curbuf]->ctext_w : 0; }
