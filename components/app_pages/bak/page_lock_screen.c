#include "page_lock_screen.h"

#include "app_fonts.h"
#include "app_pages.h"
#include "lvgl.h"
#include "lv_vpg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const lv_image_dsc_t png_sunny;
extern const lv_image_dsc_t png_cloudy;
extern const lv_image_dsc_t png_overcast;
extern const lv_image_dsc_t png_light_rain;
extern const lv_image_dsc_t png_moderate_rain;
extern const lv_image_dsc_t png_heavy_rain;
extern const lv_image_dsc_t png_thundershower;
extern const lv_image_dsc_t png_light_snow;
extern const lv_image_dsc_t png_moderate_snow;
extern const lv_image_dsc_t png_heavy_snow;
extern const lv_image_dsc_t png_sleet;
extern const lv_image_dsc_t png_fog;
extern const lv_image_dsc_t png_haze;
extern const lv_image_dsc_t png_sandstorm;
extern const lv_image_dsc_t png_shower;

#define SWIPE_THRESHOLD 48

typedef struct {
  lv_obj_t *time_label;
  lv_obj_t *date_label;
  lv_obj_t *lunar_label;
  lv_obj_t *weather_label;
  lv_obj_t *weather_icon;
  lv_obj_t *gesture_overlay;
  lv_obj_t *vpg_img;
  lv_obj_t *static_img;
  lv_obj_t *hint_label;
} lock_screen_ctx_t;

typedef struct {
  int start_y;
  bool dragging;
} gesture_state_t;

static lock_screen_ctx_t *s_ctx = NULL;
static gesture_state_t s_gesture = {0, false};
static bool s_has_weather = false;
static char s_city[32] = "";

static char s_cache_time[16] = "";
static char s_cache_date[43] = "";
static char s_cache_weekday[16] = "";
static char s_cache_weather[32] = "";
static char s_cache_temp[16] = "";
static char s_cache_lunar[32] = "";

static const lv_image_dsc_t *get_weather_icon(const char *weather) {
  if (strstr(weather, "雷阵雨"))
    return &png_thundershower;
  if (strstr(weather, "大雨"))
    return &png_heavy_rain;
  if (strstr(weather, "中雨"))
    return &png_moderate_rain;
  if (strstr(weather, "小雨"))
    return &png_light_rain;
  if (strstr(weather, "雨夹雪"))
    return &png_sleet;
  if (strstr(weather, "大雪"))
    return &png_heavy_snow;
  if (strstr(weather, "中雪"))
    return &png_moderate_snow;
  if (strstr(weather, "小雪"))
    return &png_light_snow;
  if (strstr(weather, "阵雨"))
    return &png_shower;
  if (strstr(weather, "多云"))
    return &png_cloudy;
  if (strstr(weather, "晴"))
    return &png_sunny;
  if (strstr(weather, "阴"))
    return &png_overcast;
  if (strstr(weather, "雾"))
    return &png_fog;
  if (strstr(weather, "霾"))
    return &png_haze;
  if (strstr(weather, "沙尘"))
    return &png_sandstorm;
  return &png_sunny;
}

static void gesture_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);

  switch (code) {
  case LV_EVENT_PRESSED: {
    lv_indev_t *indev = lv_indev_active();
    if (indev) {
      lv_point_t pos;
      lv_indev_get_point(indev, &pos);
      s_gesture.start_y = pos.y;
    }
    s_gesture.dragging = true;
    break;
  }
  case LV_EVENT_PRESSING:
    break;
  case LV_EVENT_RELEASED:
    if (s_gesture.dragging && s_ctx && s_ctx->gesture_overlay) {
      lv_indev_t *indev = lv_indev_active();
      if (indev) {
        lv_point_t pos;
        lv_indev_get_point(indev, &pos);
        int delta = pos.y - s_gesture.start_y;
        if (delta < -SWIPE_THRESHOLD) {
          if (app_pages_pm && app_page(APP_PAGE_CHAT_VPG)) {
            pm_push(app_pages_pm, app_page(APP_PAGE_CHAT_VPG));
          }
        }
      }
    }
    s_gesture.dragging = false;
    s_gesture.start_y = 0;
    break;
  case LV_EVENT_LONG_PRESSED:
    s_gesture.dragging = false;
    if (app_pages_pm && app_page(APP_PAGE_LOCK_SCREEN_SETTINGS)) {
      pm_push(app_pages_pm, app_page(APP_PAGE_LOCK_SCREEN_SETTINGS));
    }
    break;
  default:
    break;
  }
}

static void apply_time_layout(void) {
  if (!s_ctx || app_lock_screen_style == APP_LOCK_STYLE_VPG) return;

  int32_t y;
  if (s_has_weather) {
    y = 25;
  } else {
    int32_t time_h = lv_font_get_line_height(APP_FONT_TIME);
    int32_t date_h = lv_font_get_line_height(APP_FONT_DATE);
    int32_t lunar_h = lv_font_get_line_height(APP_FONT_LUNAR);
    int32_t total_h = time_h + 8 + date_h + 4 + lunar_h;
    y = (LV_VER_RES - total_h) / 2;
  }
  lv_obj_align(s_ctx->time_label, LV_ALIGN_TOP_MID, 0, y);
  lv_obj_align_to(s_ctx->date_label, s_ctx->time_label, LV_ALIGN_OUT_BOTTOM_MID, 0, 8);
  lv_obj_align_to(s_ctx->lunar_label, s_ctx->date_label, LV_ALIGN_OUT_BOTTOM_MID, 0, 4);
}

static void on_create(lv_obj_t *root, void *user_data) {
  (void)user_data;

  s_ctx = (lock_screen_ctx_t *)calloc(1, sizeof(lock_screen_ctx_t));

  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);

  s_ctx->time_label = lv_label_create(root);
  lv_label_set_text(s_ctx->time_label, "");
  lv_obj_set_style_text_font(s_ctx->time_label, APP_FONT_TIME, 0);
  lv_obj_set_style_text_color(s_ctx->time_label, lv_color_white(), 0);
  lv_obj_align(s_ctx->time_label, LV_ALIGN_TOP_MID, 0, 25);

  s_ctx->date_label = lv_label_create(root);
  lv_label_set_text(s_ctx->date_label, "");
  lv_obj_set_style_text_font(s_ctx->date_label, APP_FONT_DATE, 0);
  lv_obj_set_style_text_color(s_ctx->date_label, lv_color_hex(0xBEBEBE), 0);
  lv_obj_align_to(s_ctx->date_label, s_ctx->time_label, LV_ALIGN_OUT_BOTTOM_MID,
                  0, 8);

  s_ctx->lunar_label = lv_label_create(root);
  lv_label_set_text(s_ctx->lunar_label, "");
  lv_obj_set_style_text_font(s_ctx->lunar_label, APP_FONT_LUNAR, 0);
  lv_obj_set_style_text_color(s_ctx->lunar_label, lv_color_hex(0x8C8C8C), 0);
  lv_obj_align_to(s_ctx->lunar_label, s_ctx->date_label,
                  LV_ALIGN_OUT_BOTTOM_MID, 0, 4);

  s_ctx->weather_label = lv_label_create(root);
  lv_label_set_text(s_ctx->weather_label, "");
  lv_obj_set_style_text_font(s_ctx->weather_label, APP_FONT_WEATHER, 0);
  lv_obj_set_style_text_color(s_ctx->weather_label, lv_color_white(), 0);
  lv_obj_align(s_ctx->weather_label, LV_ALIGN_TOP_MID, 0, 190);

  s_ctx->weather_icon = lv_image_create(root);
  lv_obj_set_align(s_ctx->weather_icon, LV_ALIGN_BOTTOM_RIGHT);
  lv_obj_set_style_pad_right(s_ctx->weather_icon, 25, 0);
  lv_obj_set_style_pad_bottom(s_ctx->weather_icon, 25, 0);
  lv_obj_add_flag(s_ctx->weather_icon, LV_OBJ_FLAG_HIDDEN);

  s_ctx->vpg_img = NULL;
  s_ctx->static_img = NULL;
  if (app_lock_screen_style == APP_LOCK_STYLE_VPG) {
    lv_obj_add_flag(s_ctx->time_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ctx->date_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ctx->lunar_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ctx->weather_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ctx->weather_icon, LV_OBJ_FLAG_HIDDEN);

    /* Try VPG first — if the file lacks the VPG magic, fall back to static image */
    s_ctx->vpg_img = lv_vpg_create(root);
    lv_obj_set_size(s_ctx->vpg_img, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(s_ctx->vpg_img, 0, 0);
    lv_obj_clear_flag(s_ctx->vpg_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    static const char *media_path = "P:/lock_screen.vpg";
    lv_vpg_set_src(s_ctx->vpg_img, (const void *)media_path);

    /* lv_vpg_set_src() only calls lv_image_set_src() when VPG magic matches.
       If the source is still NULL, the file is a regular image (PNG/JPG/GIF). */
    if (lv_image_get_src(s_ctx->vpg_img) == NULL) {
      lv_obj_delete(s_ctx->vpg_img);
      s_ctx->vpg_img = NULL;

      s_ctx->static_img = lv_image_create(root);
      lv_obj_set_size(s_ctx->static_img, LV_HOR_RES, LV_VER_RES);
      lv_obj_set_pos(s_ctx->static_img, 0, 0);
      lv_obj_clear_flag(s_ctx->static_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
      lv_image_set_src(s_ctx->static_img, media_path);

      /* File doesn't exist or unsupported format — show hint */
      if (lv_image_get_src(s_ctx->static_img) == NULL) {
        lv_obj_delete(s_ctx->static_img);
        s_ctx->static_img = NULL;

        s_ctx->hint_label = lv_label_create(root);
        lv_label_set_text(s_ctx->hint_label,
            "图片动图不存在，请长按打开设置，点击蓝牙传输");
        lv_obj_set_style_text_font(s_ctx->hint_label, APP_FONT_TITLE, 0);
        lv_obj_set_style_text_color(s_ctx->hint_label,
            lv_color_hex(0x888888), 0);
        lv_obj_set_width(s_ctx->hint_label, LV_PCT(80));
        lv_label_set_long_mode(s_ctx->hint_label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(s_ctx->hint_label,
            LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(s_ctx->hint_label, LV_ALIGN_CENTER, 0, 0);
      }
    }
  }

  s_ctx->gesture_overlay = lv_obj_create(root);
  lv_obj_remove_style_all(s_ctx->gesture_overlay);
  lv_obj_set_size(s_ctx->gesture_overlay, LV_PCT(100), LV_PCT(100));
  lv_obj_set_pos(s_ctx->gesture_overlay, 0, 0);
  lv_obj_add_flag(s_ctx->gesture_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_ctx->gesture_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s_ctx->gesture_overlay, gesture_cb, LV_EVENT_PRESSED,
                      NULL);
  lv_obj_add_event_cb(s_ctx->gesture_overlay, gesture_cb, LV_EVENT_PRESSING,
                      NULL);
  lv_obj_add_event_cb(s_ctx->gesture_overlay, gesture_cb, LV_EVENT_RELEASED,
                       NULL);
  lv_obj_add_event_cb(s_ctx->gesture_overlay, gesture_cb,
                       LV_EVENT_LONG_PRESSED, NULL);

  /* Try nav_data first (set by pm_push_with_data), fallback to static cache */
  const app_display_state_t *nav = NULL;
  size_t nav_len = 0;
  if (app_page(APP_PAGE_LOCK_SCREEN)) {
    nav = (const app_display_state_t *)pm_get_nav_data(
        app_page(APP_PAGE_LOCK_SCREEN), &nav_len);
  }

  const char *init_time = s_cache_time;
  const char *init_date = s_cache_date;
  const char *init_weekday = s_cache_weekday;
  const char *init_weather = s_cache_weather;
  const char *init_temp = s_cache_temp;
  const char *init_lunar = s_cache_lunar;
  const char *init_city = s_city;

  if (nav && nav_len >= sizeof(app_display_state_t)) {
    if (nav->time[0])      init_time = nav->time;
    if (nav->date[0])      init_date = nav->date;
    if (nav->weekday[0])   init_weekday = nav->weekday;
    if (nav->weather[0])   init_weather = nav->weather;
    if (nav->temp[0])      init_temp = nav->temp;
    if (nav->lunar_date[0]) init_lunar = nav->lunar_date;
    if (nav->city[0])      init_city = nav->city;
  }

  if (init_time[0]) {
    lv_label_set_text(s_ctx->time_label, init_time);
    char buf[64];
    snprintf(buf, sizeof(buf), "%s %s", init_date, init_weekday);
    lv_label_set_text(s_ctx->date_label, buf);
    lv_obj_align_to(s_ctx->date_label, s_ctx->time_label,
                    LV_ALIGN_OUT_BOTTOM_MID, 0, 8);
  }

  if (init_weather[0] && app_lock_screen_style != APP_LOCK_STYLE_VPG) {
    char buf[96];
    snprintf(buf, sizeof(buf), "%s | %s", init_weather, init_temp);
    lv_label_set_text(s_ctx->weather_label, buf);
    lv_image_set_src(s_ctx->weather_icon, get_weather_icon(init_weather));
    lv_obj_clear_flag(s_ctx->weather_icon, LV_OBJ_FLAG_HIDDEN);
  }

  if (init_lunar[0]) {
    char buf[96];
    if (init_city[0] != '\0') {
      snprintf(buf, sizeof(buf), "%s · %s", init_lunar, init_city);
    } else {
      snprintf(buf, sizeof(buf), "%s", init_lunar);
    }
    lv_label_set_text(s_ctx->lunar_label, buf);
    lv_obj_align_to(s_ctx->lunar_label, s_ctx->date_label,
                    LV_ALIGN_OUT_BOTTOM_MID, 0, 4);
  }

  s_has_weather = (init_weather[0] != '\0');
  apply_time_layout();
}

static void on_show(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
}

static void on_hide(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
  s_gesture.dragging = false;
  s_gesture.start_y = 0;
}

static void on_destroy(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
  if (s_ctx) {
    free(s_ctx);
    s_ctx = NULL;
  }
  s_gesture.dragging = false;
  s_gesture.start_y = 0;
}

static void on_event(lv_obj_t *root, int event_id, const void *data,
                     size_t data_len, void *user_data) {
  (void)root;
  (void)user_data;

  if (!s_ctx) {
    return;
  }

  switch (event_id) {
  case APP_EVT_TIME_UPDATE:
    if (data && data_len >= sizeof(app_time_event_t)) {
      const app_time_event_t *td = (const app_time_event_t *)data;
      snprintf(s_cache_time, sizeof(s_cache_time), "%s", td->time);
      snprintf(s_cache_date, sizeof(s_cache_date), "%s", td->date);
      snprintf(s_cache_weekday, sizeof(s_cache_weekday), "%s", td->weekday);
      lv_label_set_text(s_ctx->time_label, s_cache_time);
      char buf[64];
      snprintf(buf, sizeof(buf), "%s %s", s_cache_date, s_cache_weekday);
      lv_label_set_text(s_ctx->date_label, buf);
      lv_obj_align_to(s_ctx->date_label, s_ctx->time_label,
                      LV_ALIGN_OUT_BOTTOM_MID, 0, 8);
    }
    break;
  case APP_EVT_WEATHER_UPDATE:
    if (data && data_len >= sizeof(app_weather_event_t)) {
      if (app_lock_screen_style == APP_LOCK_STYLE_VPG) break;
      const app_weather_event_t *wd = (const app_weather_event_t *)data;
      snprintf(s_cache_weather, sizeof(s_cache_weather), "%s", wd->weather);
      snprintf(s_cache_temp, sizeof(s_cache_temp), "%s", wd->temp);
      snprintf(s_city, sizeof(s_city), "%s", wd->city);
      char buf[96];
      snprintf(buf, sizeof(buf), "%s | %s", s_cache_weather, s_cache_temp);
      lv_label_set_text(s_ctx->weather_label, buf);

      if (s_cache_weather[0] != '\0') {
        lv_image_set_src(s_ctx->weather_icon, get_weather_icon(s_cache_weather));
        lv_obj_clear_flag(s_ctx->weather_icon, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_image_set_src(s_ctx->weather_icon, NULL);
        lv_obj_add_flag(s_ctx->weather_icon, LV_OBJ_FLAG_HIDDEN);
      }

      bool prev = s_has_weather;
      s_has_weather = (s_cache_weather[0] != '\0');
      if (s_has_weather != prev) {
        apply_time_layout();
      }
    }
    break;
  case APP_EVT_LUNAR_UPDATE:
    if (data && data_len >= sizeof(app_lunar_event_t)) {
      const app_lunar_event_t *ld = (const app_lunar_event_t *)data;
      snprintf(s_cache_lunar, sizeof(s_cache_lunar), "%s", ld->lunar_date);
      char buf[96];
      if (s_city[0] != '\0') {
        snprintf(buf, sizeof(buf), "%s · %s", s_cache_lunar, s_city);
      } else {
        snprintf(buf, sizeof(buf), "%s", s_cache_lunar);
      }
      lv_label_set_text(s_ctx->lunar_label, buf);
      lv_obj_align_to(s_ctx->lunar_label, s_ctx->date_label,
                      LV_ALIGN_OUT_BOTTOM_MID, 0, 4);
    }
    break;
  default:
    break;
  }
}

const pm_page_cbs_t page_lock_screen_cbs = {
    .on_create = on_create,
    .on_show = on_show,
    .on_hide = on_hide,
    .on_destroy = on_destroy,
    .on_event = on_event,
};
