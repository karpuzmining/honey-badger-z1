#ifndef HOST_LV_CONF_H
#define HOST_LV_CONF_H

/* Hardware-independent settings come directly from the firmware configuration. */
#define heap_caps_malloc(size, caps) malloc(size)
#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_DMA 0
#include <stdlib.h>
#include "../../main/lv_conf.h"

#undef LV_USE_OS
#define LV_USE_OS LV_OS_NONE
#undef LV_COLOR_DEPTH
#define LV_COLOR_DEPTH 16
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_LOG_PRINTF 1
#endif
