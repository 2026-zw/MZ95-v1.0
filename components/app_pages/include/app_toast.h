#ifndef APP_TOAST_H
#define APP_TOAST_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "lvgl.h"

void app_toast_init(void);
void app_toast_show(const char *text, uint32_t duration_ms);
void app_toast_show_ex(const char *text, uint32_t duration_ms,
                       uint32_t fade_ms, lv_color_t color);
void app_toast_set_font(const lv_font_t *font);
void app_toast_cancel_all(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_TOAST_H */
