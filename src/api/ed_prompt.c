#include "core.h"

int ed_prompt(const char* p, char* buf, int size) {
        return ed_prompt_c(p, buf, size, NULL);
}
