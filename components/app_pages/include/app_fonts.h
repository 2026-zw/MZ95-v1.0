#ifndef APP_FONTS_H
#define APP_FONTS_H

#include "lvgl.h"
#include "font_awesome_symbols.h"

/* ── Font declarations ── */

LV_FONT_DECLARE(font_puhui_common_20_2_no_compress);
LV_FONT_DECLARE(font_misans_heavy_time);
LV_FONT_DECLARE(font_misans_medium_wdr);
LV_FONT_DECLARE(font_awesome_20_2);

/* ── Direct references ── */

#define APP_FONT_PUHUI_20  (&font_puhui_common_20_2_no_compress)
#define APP_FONT_HEAVY     (&font_misans_heavy_time)
#define APP_FONT_MEDIUM    (&font_misans_medium_wdr)
#define APP_FONT_ICON      (&font_awesome_20_2)

/* ── Semantic aliases ── */

#define APP_FONT_TOAST     APP_FONT_PUHUI_20
#define APP_FONT_TITLE     APP_FONT_PUHUI_20
#define APP_FONT_HINT      APP_FONT_PUHUI_20
#define APP_FONT_STATUS    APP_FONT_PUHUI_20
#define APP_FONT_CHAT      APP_FONT_PUHUI_20
#define APP_FONT_SMALL     APP_FONT_PUHUI_20
#define APP_FONT_TIME      APP_FONT_HEAVY
#define APP_FONT_DATE      APP_FONT_MEDIUM
#define APP_FONT_LUNAR     APP_FONT_MEDIUM
#define APP_FONT_WEATHER   APP_FONT_MEDIUM

#endif /* APP_FONTS_H */
