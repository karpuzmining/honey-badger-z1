#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "lvgl.h"
#include "hb_exact_display.h"
#include "hb_exact_glyphs.h"
#ifndef HB_EXACT_IMPLEMENTATION
#define HB_EXACT_IMPLEMENTATION "../../main/hb_exact_display.c"
#endif
#include HB_EXACT_IMPLEMENTATION

static uint8_t panel[320 * 170 * 2];
static _Alignas(4) uint8_t buffer[320 * 40 * 2];
static unsigned long warnings;

static void log_cb(lv_log_level_t level, const char * msg)
{
    if (level >= LV_LOG_LEVEL_WARN) {
        warnings++;
        fprintf(stderr, "%s", msg);
    }
}

static void flush(lv_display_t * d, const lv_area_t * a, uint8_t * px)
{
    int w = a->x2 - a->x1 + 1;
    int h = a->y2 - a->y1 + 1;
    /* Same conversion as the panel's swap_bytes flag. */
    lv_draw_sw_rgb565_swap(px, (uint32_t)(w * h));
    for (int y = 0; y < h; y++) {
        memcpy(panel + ((a->y1 + y) * 320 + a->x1) * 2, px + y * w * 2, (size_t)w * 2);
    }
    lv_display_flush_ready(d);
}

static uint16_t pixel(int x, int y)
{
    int i = (y * 320 + x) * 2;
    return (uint16_t)((panel[i] << 8) | panel[i + 1]);
}

static void render(lv_obj_t * scr)
{
    if (lv_screen_active() != scr) lv_screen_load(scr);
    lv_obj_update_layout(scr);
    lv_obj_invalidate(scr);
    lv_refr_now(NULL);
}

static void save(const char * dir, const char * name, lv_obj_t * scr)
{
    render(scr);
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s.raw", dir, name);
    FILE * f = fopen(path, "wb");
    assert(f);
    assert(fwrite(panel, 1, sizeof(panel), f) == sizeof(panel));
    fclose(f);
}

static unsigned int hashes[128];

static void check_font(const char * name, const lv_font_t * font, const uint32_t * cp, size_t count)
{
    const lv_font_fmt_txt_dsc_t * fd = font->dsc;
    assert(fd && fd->bpp == 4 && fd->bitmap_format == LV_FONT_FMT_TXT_PLAIN);
    assert(font->fallback == NULL);
    lv_obj_t * scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_t * l = lv_label_create(scr);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_pos(l, 10, 10);
    size_t seen = 0;

    for (size_t i = 0; i < count; i++) {
        lv_font_glyph_dsc_t g = {0};
        bool found = lv_font_get_glyph_dsc(font, &g, cp[i], 0);
        if (!found || g.is_placeholder || g.resolved_font != font) {
            fprintf(stderr, "%s: missing U+%04X\n", name, (unsigned)cp[i]);
            exit(1);
        }
        assert(g.adv_w > 0);
        lv_draw_buf_t * buf = lv_draw_buf_create(80, 80, LV_COLOR_FORMAT_A8, 0);
        assert(buf);
        if (cp[i] != ' ') {
            assert(g.box_w > 0 && g.box_h > 0);
            assert(lv_font_get_glyph_bitmap(&g, buf) != NULL);
            lv_font_glyph_release_draw_data(&g);
        }
        lv_draw_buf_destroy(buf);

        char text[4] = {0};
        if (cp[i] < 128) text[0] = (char)cp[i];
        else {
            text[0] = (char)(0xC0 | (cp[i] >> 6));
            text[1] = (char)(0x80 | (cp[i] & 63));
        }
        lv_label_set_text(l, text);
        render(scr);
        int lit = 0, x0 = 320, y0 = 170, x1 = -1, y1 = -1;
        unsigned int hash = 2166136261u;
        for (int y = 0; y < 170; y++) for (int x = 0; x < 320; x++) {
            uint16_t p = pixel(x, y);
            if (p) {
                lit++;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
                /* White text must remain neutral after the panel conversion. */
                int r = (p >> 11) & 31, gg = (p >> 5) & 63, b = p & 31;
                assert(abs(2 * r - gg) <= 3 && abs(2 * b - gg) <= 3);
                hash = (hash ^ (unsigned)((x * 173 + y * 977) + p)) * 16777619u;
            }
        }
        if (cp[i] == ' ') {
            assert(lit == 0);
        } else {
            if (lit == 0 || x1 - x0 + 1 > g.box_w || y1 - y0 + 1 > g.box_h ||
                (lit >= g.box_w * g.box_h && g.box_w > 2 && g.box_h > 2 && cp[i] != '.' && cp[i] != '-' && cp[i] != ',')) {
                fprintf(stderr, "%s: invalid rendering U+%04X (%d pixels)\n", name, (unsigned)cp[i], lit);
                exit(1);
            }
            for (size_t j = 0; j < seen; j++) assert(hashes[j] != hash);
            hashes[seen++] = hash;
        }
    }
    lv_font_glyph_dsc_t missing = {0};
    bool found = lv_font_get_glyph_dsc(font, &missing, 0x04E00, 0);
    assert(!found || missing.is_placeholder);
    printf("%s: %zu glyphs rendered, 4 bpp\n", name, count);
    static lv_obj_t * empty;
    if (!empty) empty = lv_obj_create(NULL);
    lv_screen_load(empty);
    lv_obj_delete(scr);
}

#define CHECK(f, a) check_font(#f, &f, a, sizeof(a) / sizeof((a)[0]))

int main(int argc, char ** argv)
{
    const char * dir = argc > 1 ? argv[1] : "/tmp";
    lv_init();
    lv_log_register_print_cb(log_cb);
    lv_display_t * d = lv_display_create(320, 170);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, buffer, NULL, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);

    lv_obj_t * keep = lv_screen_active();
    CHECK(hb_exact_hashrate, hb_hashrate_codepoints);
    CHECK(hb_exact_stats, hb_stats_codepoints);
    CHECK(hb_exact_footer, hb_footer_codepoints);

    lv_obj_t * main_scr = hb_exact_create_main();
    hb_exact_values_t v = {
        .hashrate = 51.77f, .temperature = 66, .power = 208, .core_mv = 882,
        .frequency = 850, .ip = "192.168.1.158",
        .uptime = 8 * 3600 + 42 * 60, .status = HB_EXACT_RUN
    };
    hb_exact_update(&v);
    save(dir, "main", main_scr);

    /* Verify that the opaque background reaches the panel in big-endian order. */
    for (int y = 0; y < 170; y++) for (int x = 0; x < 145; x++) {
        if (y >= 155) continue;
        int i = (y * 320 + x) * 2;
        assert(panel[i] == hb_exact_background.data[i + 1]);
        assert(panel[i + 1] == hb_exact_background.data[i]);
    }

    for (int i = 0; i < COUNT; i++) {
        lv_area_t a;
        lv_obj_get_coords(labels[i], &a);
        printf("label %d: %s at %d,%d-%d,%d\n", i, lv_label_get_text(labels[i]),
               (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2);
    }

    const float preview_values[] = {0.0f, 9.87f, 38.21f, 55.56f, 123.4f};
    const char * preview_text[] = {"0.00", "9.87", "38.21", "55.56", "123.4"};
    for (unsigned i = 0; i < sizeof(preview_values) / sizeof(preview_values[0]); i++) {
        v.hashrate = preview_values[i];
        hb_exact_update(&v);
        char name[32];
        snprintf(name, sizeof(name), "hashrate-%u", i);
        save(dir, name, main_scr);
        assert(strcmp(lv_label_get_text(labels[HASH]), preview_text[i]) == 0);
        assert(lv_obj_get_style_text_font(labels[HASH], LV_PART_MAIN) == &hb_exact_hashrate);
        assert(lv_obj_get_style_text_letter_space(labels[HASH], LV_PART_MAIN) == 0);
        assert(lv_obj_get_style_text_align(labels[HASH], LV_PART_MAIN) == LV_TEXT_ALIGN_RIGHT);
        assert(lv_obj_get_x(labels[HASH]) == layout[HASH].x);
        assert(lv_obj_get_width(labels[HASH]) == layout[HASH].width);
        printf("preview %s: font line height %d, width %d\n", preview_text[i],
               (int)hb_exact_hashrate.line_height, text_width(&hb_exact_hashrate, preview_text[i], 0));
    }
    /* Every combination of equal digits must fit at the same font size. */
    for (int digit = 0; digit <= 9; digit++) {
        for (int upper = 0; upper <= 1; upper++) {
            float value = (float)(digit * 11 + digit * 0.11);
            if (upper) value = (float)(100 * digit + 10 * digit + digit + digit * 0.1);
            if (upper && digit == 0) value = 100.0f;
            v.hashrate = value;
            hb_exact_update(&v);
            assert(lv_obj_get_style_text_font(labels[HASH], LV_PART_MAIN) == &hb_exact_hashrate);
            assert(lv_obj_get_style_text_letter_space(labels[HASH], LV_PART_MAIN) == 0);
            int w = text_width(&hb_exact_hashrate, lv_label_get_text(labels[HASH]), 0);
            assert(w <= layout[HASH].width);
        }
    }
    v.hashrate = 99.99f; hb_exact_update(&v);
    assert(strcmp(lv_label_get_text(labels[HASH]), "99.99") == 0);
    v.hashrate = 99.999f; hb_exact_update(&v);
    assert(strcmp(lv_label_get_text(labels[HASH]), "100.0") == 0);
    v.hashrate = 51.77f;
    hb_exact_update(&v);

    lv_obj_t * splash = hb_exact_create_splash();
    save(dir, "splash", splash);

    v.hashrate = 123.4f; v.temperature = 100; v.power = 888;
    v.core_mv = 1200; v.frequency = 1000; v.ip = "255.255.255.255";
    v.uptime = 123 * 86400; v.status = HB_EXACT_FAULT;
    hb_exact_update(&v);
    save(dir, "fault", main_scr);

    v.hashrate = 0; v.temperature = NAN; v.power = 0; v.core_mv = -1;
    v.frequency = 0; v.ip = ""; v.uptime = 0; v.status = HB_EXACT_IDLE;
    hb_exact_update(&v);
    save(dir, "idle", main_scr);

    lv_screen_load(keep);
    lv_obj_delete(main_scr);
    lv_obj_delete(splash);
    assert(warnings == 0);
    lv_deinit();
    return 0;
}
