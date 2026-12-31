#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

LV_FONT_DECLARE(hb_exact_hashrate);
LV_FONT_DECLARE(hb_exact_stats);
LV_FONT_DECLARE(hb_exact_footer);

typedef enum {
    HB_EXACT_IDLE,
    HB_EXACT_RUN,
    HB_EXACT_FAULT,
} hb_exact_status_t;

typedef struct {
    float hashrate;
    float temperature;
    float power;
    float input_power; /* 0 or NAN selects output power */
    float core_mv;
    float frequency;
    const char * ip;
    uint32_t uptime;
    hb_exact_status_t status;
} hb_exact_values_t;

lv_obj_t * hb_exact_create_main(void);
lv_obj_t * hb_exact_create_splash(void);
void hb_exact_update(const hb_exact_values_t * values);
