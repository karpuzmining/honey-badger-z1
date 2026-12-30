#include <math.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "hb_exact_display.h"

extern const lv_image_dsc_t hb_exact_background;
extern const lv_image_dsc_t hb_exact_splash;

enum { HASH, TEMP, POWER, CORE, FREQ, IP, UPTIME, STATUS, ASIC, COUNT };
static lv_obj_t * labels[COUNT];
static lv_obj_t * status_dot;
static lv_obj_t * asic_dot;

static const struct {
    int x, baseline, width;
    const lv_font_t * font;
} layout[COUNT] = {
    [HASH]   = {153, 76, 161, &hb_exact_hashrate},
    [TEMP]   = {182, 107, 49, &hb_exact_stats},
    [POWER]  = {260, 107, 57, &hb_exact_stats},
    [CORE]   = {181, 138, 50, &hb_exact_stats},
    [FREQ]   = {262, 138, 56, &hb_exact_stats},
    [IP]     = {28, 165, 78, &hb_exact_footer},
    [UPTIME] = {166, 165, 70, &hb_exact_footer},
    [STATUS] = {286, 16, 32, &hb_exact_footer},
    [ASIC]   = {263, 165, 55, &hb_exact_footer},
};

static lv_obj_t * background(const lv_image_dsc_t * image)
{
    lv_obj_t * scr = lv_obj_create(NULL);
    lv_obj_set_style_pad_all(scr, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(scr, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(scr, 0, LV_PART_MAIN);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t * img = lv_image_create(scr);
    lv_image_set_src(img, image);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return scr;
}

static int text_width(const lv_font_t * font, const char * text, int spacing)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font, spacing, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

static bool hb_exact_input_power_fits(float power)
{
    if (!isfinite(power) || power <= 0 || power >= 1000) return false;
    char text[16];
    snprintf(text, sizeof(text), "%d W", (int)lroundf(power));
    if (lroundf(power) <= 0) return false;
    lv_font_glyph_dsc_t g = {0};
    int bearing = 0;
    const lv_font_t * font = layout[POWER].font;
    if (lv_font_get_glyph_dsc(font, &g, (uint8_t)text[0], (uint8_t)text[1])) {
        bearing = g.ofs_x;
    }
    return text_width(font, text, 0) - bearing <= layout[POWER].width;
}

static void set_value(int i, const char * text)
{
    if (!labels[i]) return;
    lv_obj_t * label = labels[i];
    const lv_font_t * font = layout[i].font;
    int spacing = 0;

    if (i == HASH) {
        /* Fixed font, spacing and box for every hashrate value. */
        lv_obj_set_style_text_font(label, &hb_exact_hashrate, LV_PART_MAIN);
        lv_obj_set_style_text_letter_space(label, 0, LV_PART_MAIN);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_set_pos(label, layout[HASH].x,
                       layout[HASH].baseline - (font->line_height - font->base_line));
        lv_obj_set_size(label, layout[HASH].width, font->line_height);
        if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
        return;
    }

    lv_font_glyph_dsc_t g = {0};
    int bearing = 0;
    if (text[0] && lv_font_get_glyph_dsc(font, &g, (uint8_t)text[0], (uint8_t)text[1])) {
        bearing = g.ofs_x;
    }

    int len = (int)strlen(text);
    int width = text_width(font, text, 0) - bearing;
    int available = layout[i].width;
    if (width > available && len > 1) {
        spacing = -((width - available + len - 2) / (len - 1));
        if (spacing < -1) spacing = -1;
    }
    if (text_width(font, text, spacing) - bearing > available + 2 &&
        (i == TEMP || i == POWER || i == CORE || i == FREQ)) {
        font = &hb_exact_footer;
        spacing = 0;
        if (text[0] && lv_font_get_glyph_dsc(font, &g, (uint8_t)text[0], 0)) bearing = g.ofs_x;
    } else if (text_width(font, text, spacing) - bearing > available + 2 &&
               (i == IP || i == UPTIME)) {
        spacing = -2;
    }

    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(label, spacing, LV_PART_MAIN);
    lv_obj_set_pos(label, layout[i].x - bearing,
                   layout[i].baseline - (font->line_height - font->base_line));
    lv_obj_set_size(label, available + bearing + 2, font->line_height);
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

static lv_obj_t * dot(lv_obj_t * scr, int x, int y, int size)
{
    lv_obj_t * d = lv_obj_create(scr);
    lv_obj_remove_style_all(d);
    lv_obj_set_pos(d, x, y);
    lv_obj_set_size(d, size, size);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(d, lv_color_hex(0x8C8C8C), LV_PART_MAIN);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return d;
}

static void deleted(lv_event_t * e)
{
    (void)e;
    memset(labels, 0, sizeof(labels));
    status_dot = NULL;
    asic_dot = NULL;
}

lv_obj_t * hb_exact_create_splash(void)
{
    return background(&hb_exact_splash);
}

lv_obj_t * hb_exact_create_main(void)
{
    lv_obj_t * scr = background(&hb_exact_background);
    for (int i = 0; i < COUNT; i++) {
        lv_obj_t * l = lv_label_create(scr);
        lv_obj_remove_style_all(l);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_color(l, lv_color_white(), LV_PART_MAIN);
        lv_label_set_text(l, "");
        labels[i] = l;
    }
    /* Move the background's unit to the heading row so the full-size number fits. */
    lv_obj_t * unit_mask = lv_obj_create(scr);
    lv_obj_remove_style_all(unit_mask);
    lv_obj_set_pos(unit_mask, 274, 59);
    lv_obj_set_size(unit_mask, 46, 17);
    lv_obj_set_style_bg_color(unit_mask, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(unit_mask, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_remove_flag(unit_mask, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(unit_mask, 1);

    lv_obj_t * unit = lv_label_create(scr);
    lv_obj_remove_style_all(unit);
    lv_label_set_long_mode(unit, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(unit, &hb_exact_stats, LV_PART_MAIN);
    lv_obj_set_style_text_color(unit, lv_color_hex(0x68FFFF), LV_PART_MAIN);
    lv_obj_set_style_text_align(unit, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_label_set_text(unit, "kSol/s");
    lv_obj_set_pos(unit, 264, 25);
    lv_obj_set_size(unit, 50, hb_exact_stats.line_height);

    status_dot = dot(scr, 275, 8, 8);
    asic_dot = dot(scr, 254, 158, 7);
    lv_obj_add_event_cb(scr, deleted, LV_EVENT_DELETE, NULL);
    const hb_exact_values_t initial = {
        .hashrate = 0, .temperature = NAN, .power = NAN, .core_mv = NAN,
        .frequency = NAN, .ip = "0.0.0.0", .uptime = 0, .status = HB_EXACT_IDLE
    };
    hb_exact_update(&initial);
    return scr;
}

void hb_exact_update(const hb_exact_values_t * v)
{
    if (!labels[HASH]) return;
    char b[48];
    float h = isfinite(v->hashrate) && v->hashrate > 0 ? v->hashrate : 0;
    if (h < 100.0f) {
        snprintf(b, sizeof(b), "%.2f", (double)h);
        if (strcmp(b, "100.00") == 0) strcpy(b, "100.0");
    }
    else if (h < 999.95f) snprintf(b, sizeof(b), "%.1f", (double)h);
    else if (h <= 99999.0f) snprintf(b, sizeof(b), "%.0f", (double)h);
    else snprintf(b, sizeof(b), "--");
    set_value(HASH, b);

    if (isfinite(v->temperature) && v->temperature > 0 && v->temperature < 150)
        snprintf(b, sizeof(b), "%d°C", (int)lroundf(v->temperature));
    else snprintf(b, sizeof(b), "--°C");
    set_value(TEMP, b);

    float shown_power = v->power;
    if (hb_exact_input_power_fits(v->input_power)) {
        shown_power = v->input_power;
    }
    if (isfinite(shown_power) && shown_power >= 0 && shown_power < 10000)
        snprintf(b, sizeof(b), "%d W", (int)lroundf(shown_power));
    else snprintf(b, sizeof(b), "-- W");
    set_value(POWER, b);

    if (isfinite(v->core_mv) && v->core_mv > 0 && v->core_mv < 10000)
        snprintf(b, sizeof(b), "%d mV", (int)lroundf(v->core_mv));
    else snprintf(b, sizeof(b), "-- mV");
    set_value(CORE, b);

    if (isfinite(v->frequency) && v->frequency >= 0 && v->frequency < 10000)
        snprintf(b, sizeof(b), "%d MHz", (int)lroundf(v->frequency));
    else snprintf(b, sizeof(b), "-- MHz");
    set_value(FREQ, b);

    set_value(IP, v->ip && v->ip[0] ? v->ip : "0.0.0.0");
    uint32_t days = v->uptime / 86400;
    snprintf(b, sizeof(b), "%" PRIu32 "d %02" PRIu32 "h %02" PRIu32 "m",
             days, (v->uptime / 3600) % 24, (v->uptime / 60) % 60);
    set_value(UPTIME, b);

    uint32_t color = 0x8C8C8C;
    const char * status = "IDLE";
    const char * asic = "IDLE";
    if (v->status == HB_EXACT_RUN) {
        color = 0x60ED36;
        status = "RUN";
        asic = "ASIC OK";
    } else if (v->status == HB_EXACT_FAULT) {
        color = 0xFF3030;
        status = "FAULT";
        asic = "FAULT";
    }
    set_value(STATUS, status);
    set_value(ASIC, asic);
    if (v->status != HB_EXACT_RUN) {
        int w = text_width(&hb_exact_footer, status, 0);
        int right = 313;
        int x = right - w;
        if (x > 286) x = 286;
        lv_obj_set_x(labels[STATUS], x);
        lv_obj_set_width(labels[STATUS], 320 - x);
        lv_obj_set_x(status_dot, x - 11);
    } else {
        lv_obj_set_x(status_dot, 275);
    }
    lv_obj_set_style_bg_color(status_dot, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_bg_color(asic_dot, lv_color_hex(color), LV_PART_MAIN);
}

