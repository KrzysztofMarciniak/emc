#include "core.h"

/* 1 when emc runs in safe mode (--safe, EMC_SAFE=1, or the previous start died
 * while loading scripts): entrypoint.c loads only the core scripts and
 * ~/.emc.c is skipped */
int ed_safe(void)
{
    return safe_mode;
}
