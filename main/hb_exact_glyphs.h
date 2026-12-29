#pragma once
#include <stdint.h>
#include "hb_exact_display.h"

/* Every character emitted by the corresponding live display labels. */
static const uint32_t hb_hashrate_codepoints[] = {
    '0','1','2','3','4','5','6','7','8','9','.',',',':','%','-',' '
};
static const uint32_t hb_stats_codepoints[] = {
    '0','1','2','3','4','5','6','7','8','9','.',',',':','%','-',' ',
    'k','S','o','l','/','s',0x00B0,'C','W','m','V','M','H','z'
};
static const uint32_t hb_footer_codepoints[] = {
    '0','1','2','3','4','5','6','7','8','9','.',',',':','%','-',' ',
    'k','S','o','l','/','s',0x00B0,'C','W','m','V','M','H','z','d','h',
    'R','U','N','A','I','O','K','D','L','E','F','T'
};
