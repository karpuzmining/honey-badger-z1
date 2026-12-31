#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#include "unity.h"
#include "lvgl.h"
#include "hb_exact_glyphs.h"

TEST_CASE("Honey Badger display fonts contain every required glyph", "[display]")
{
    const struct {
        const lv_font_t * font;
        const uint32_t * cp;
        size_t count;
    } fonts[] = {
        {&hb_exact_hashrate, hb_hashrate_codepoints, sizeof(hb_hashrate_codepoints) / sizeof(hb_hashrate_codepoints[0])},
        {&hb_exact_stats, hb_stats_codepoints, sizeof(hb_stats_codepoints) / sizeof(hb_stats_codepoints[0])},
        {&hb_exact_footer, hb_footer_codepoints, sizeof(hb_footer_codepoints) / sizeof(hb_footer_codepoints[0])},
    };

    for (size_t f = 0; f < sizeof(fonts) / sizeof(fonts[0]); f++) {
        const lv_font_fmt_txt_dsc_t * dsc = fonts[f].font->dsc;
        TEST_ASSERT_NOT_NULL(dsc);
        TEST_ASSERT_EQUAL_INT(4, dsc->bpp);
        for (size_t i = 0; i < fonts[f].count; i++) {
            uint32_t cp = fonts[f].cp[i];
            lv_font_glyph_dsc_t g = {0};
            char message[40];
            snprintf(message, sizeof(message), "Missing display glyph U+%04X", (unsigned)cp);
            bool found = lv_font_get_glyph_dsc(fonts[f].font, &g, cp, 0);
            TEST_ASSERT_TRUE_MESSAGE(found, message);
            TEST_ASSERT_FALSE_MESSAGE(g.is_placeholder, message);
            TEST_ASSERT_TRUE_MESSAGE(g.resolved_font == fonts[f].font, message);
            TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(0, g.adv_w, message);
            if (cp != ' ') {
                TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(0, g.box_w, message);
                TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(0, g.box_h, message);
            }
        }
    }
}
