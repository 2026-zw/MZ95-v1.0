#include "page_wifi_config.h"
#include "app_fonts.h"
#include "app_pages.h"
#include "lvgl.h"

#include <stdlib.h>

#if defined(ESP_PLATFORM) && LV_USE_GIF
extern const uint8_t wifi_signal_gif_start[] asm("_binary_wifi_config_signal_gif_start");
extern const uint8_t wifi_signal_gif_end[] asm("_binary_wifi_config_signal_gif_end");

static lv_image_dsc_t wifi_signal_gif = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RAW},
    .data = wifi_signal_gif_start,
};
#endif

typedef struct {
  lv_obj_t *wifi_icon;
#if defined(ESP_PLATFORM) && LV_USE_GIF
  lv_obj_t *wifi_gif;
#endif
  lv_obj_t *ssid_label;
  lv_obj_t *ripple_layer;
} wifi_config_ctx_t;

static wifi_config_ctx_t *s_ctx = NULL;

static void ripple_opa_cb(void *var, int32_t v) {
  lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void wifi_icon_opa_cb(void *var, int32_t opa) {
  lv_obj_set_style_text_opa((lv_obj_t *)var, (lv_opa_t)opa, 0);
}

static void dot_ready_cb(lv_anim_t *a) {
  lv_obj_t *dot = (lv_obj_t *)a->var;
  lv_obj_del(dot);
}

static void root_click_cb(lv_event_t *e) {
  if (!s_ctx || !s_ctx->ripple_layer) return;

  lv_point_t pos;
  lv_indev_t *indev = lv_indev_active();
  if (!indev) return;
  lv_indev_get_point(indev, &pos);

  lv_obj_t *dot = lv_obj_create(s_ctx->ripple_layer);
  lv_obj_remove_style_all(dot);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(0x4488FF), 0);
  lv_obj_set_size(dot, 24, 24);
  lv_obj_set_pos(dot, pos.x - 12, pos.y - 12);
  lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

  lv_anim_t fade;
  lv_anim_init(&fade);
  lv_anim_set_var(&fade, dot);
  lv_anim_set_exec_cb(&fade, ripple_opa_cb);
  lv_anim_set_values(&fade, LV_OPA_COVER, LV_OPA_TRANSP);
  lv_anim_set_time(&fade, 800);
  lv_anim_set_delay(&fade, 300);
  lv_anim_set_ready_cb(&fade, dot_ready_cb);
  lv_anim_start(&fade);
}

static void on_create(lv_obj_t *root, void *user_data) {
  (void)user_data;

  s_ctx = (wifi_config_ctx_t *)calloc(1, sizeof(wifi_config_ctx_t));

  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);

  lv_obj_t *content = lv_obj_create(root);
  lv_obj_remove_style_all(content);
  lv_obj_set_size(content, LV_PCT(88), LV_SIZE_CONTENT);
  lv_obj_center(content);
  lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(content, 6, 0);
  lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *icon_box = lv_obj_create(content);
  lv_obj_remove_style_all(icon_box);
  lv_obj_set_size(icon_box, 54, 48);
  lv_obj_clear_flag(icon_box, LV_OBJ_FLAG_SCROLLABLE);

#if defined(ESP_PLATFORM) && LV_USE_GIF
  // Replace assets/images/wifi_config_signal.gif and rebuild to update the animation.
  wifi_signal_gif.data_size = wifi_signal_gif_end - wifi_signal_gif_start;
  s_ctx->wifi_gif = lv_gif_create(icon_box);
  lv_gif_set_src(s_ctx->wifi_gif, &wifi_signal_gif);
  if (lv_gif_is_loaded(s_ctx->wifi_gif)) {
    lv_obj_center(s_ctx->wifi_gif);
  } else {
    lv_obj_delete(s_ctx->wifi_gif);
    s_ctx->wifi_gif = NULL;
  }
  if (!s_ctx->wifi_gif)
#endif
  {
    s_ctx->wifi_icon = lv_label_create(icon_box);
    lv_label_set_text(s_ctx->wifi_icon, LV_SYMBOL_WIFI);
#if LV_FONT_MONTSERRAT_14
    lv_obj_set_style_text_font(s_ctx->wifi_icon, &lv_font_montserrat_14, 0);
#endif
    lv_obj_set_style_text_color(s_ctx->wifi_icon, lv_color_hex(0x4488FF), 0);
    lv_obj_update_layout(s_ctx->wifi_icon);
    lv_obj_set_style_transform_pivot_x(s_ctx->wifi_icon,
                                       lv_obj_get_width(s_ctx->wifi_icon) / 2, 0);
    lv_obj_set_style_transform_pivot_y(s_ctx->wifi_icon,
                                       lv_obj_get_height(s_ctx->wifi_icon) / 2, 0);
    lv_obj_set_style_transform_scale(s_ctx->wifi_icon, 640, 0);
    lv_obj_center(s_ctx->wifi_icon);
  }

  lv_obj_t *hint = lv_label_create(content);
  lv_label_set_text(hint, "请连接WIFI");
  lv_obj_set_style_text_font(hint, APP_FONT_HINT, 0);
  lv_obj_set_style_text_color(hint, lv_color_hex(0xAAAAAA), 0);
  lv_obj_set_width(hint, LV_PCT(100));
  lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);

  s_ctx->ssid_label = lv_label_create(content);
  lv_label_set_text(s_ctx->ssid_label, "");
  lv_obj_set_style_text_font(s_ctx->ssid_label, APP_FONT_HINT, 0);
  lv_obj_set_style_text_color(s_ctx->ssid_label, lv_color_hex(0x4488FF), 0);
  lv_label_set_long_mode(s_ctx->ssid_label, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(s_ctx->ssid_label, LV_PCT(100));
  lv_obj_set_style_text_align(s_ctx->ssid_label, LV_TEXT_ALIGN_CENTER, 0);

  s_ctx->ripple_layer = lv_obj_create(root);
  lv_obj_remove_style_all(s_ctx->ripple_layer);
  lv_obj_set_size(s_ctx->ripple_layer, LV_PCT(100), LV_PCT(100));
  lv_obj_set_pos(s_ctx->ripple_layer, 0, 0);
  lv_obj_clear_flag(s_ctx->ripple_layer, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_ctx->ripple_layer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_ctx->ripple_layer, root_click_cb, LV_EVENT_CLICKED,
                      NULL);
}

static void on_show(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
  if (!s_ctx) return;

#if defined(ESP_PLATFORM) && LV_USE_GIF
  if (s_ctx->wifi_gif) {
    lv_gif_resume(s_ctx->wifi_gif);
    return;
  }
#endif

  lv_anim_t pulse;
  lv_anim_init(&pulse);
  lv_anim_set_var(&pulse, s_ctx->wifi_icon);
  lv_anim_set_exec_cb(&pulse, wifi_icon_opa_cb);
  lv_anim_set_values(&pulse, LV_OPA_40, LV_OPA_COVER);
  lv_anim_set_duration(&pulse, 650);
  lv_anim_set_reverse_duration(&pulse, 650);
  lv_anim_set_repeat_count(&pulse, LV_ANIM_REPEAT_INFINITE);
  lv_anim_start(&pulse);
}

static void on_hide(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
  if (!s_ctx) return;
#if defined(ESP_PLATFORM) && LV_USE_GIF
  if (s_ctx->wifi_gif) {
    lv_gif_pause(s_ctx->wifi_gif);
    return;
  }
#endif
  lv_anim_delete(s_ctx->wifi_icon, wifi_icon_opa_cb);
}

static void on_destroy(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
  if (s_ctx) { free(s_ctx); s_ctx = NULL; }
}

static void on_event(lv_obj_t *root, int event_id, const void *data,
                     size_t data_len, void *user_data) {
  (void)root;
  (void)user_data;

  if (!s_ctx)
    return;

  switch (event_id) {
  case APP_EVT_WIFI_CONFIG_SSID:
    if (data && data_len >= sizeof(app_wifi_config_event_t)) {
      const app_wifi_config_event_t *evt =
          (const app_wifi_config_event_t *)data;
      lv_label_set_text(s_ctx->ssid_label, evt->ssid);
    }
    break;
  default:
    break;
  }
}

const pm_page_cbs_t page_wifi_config_cbs = {
    .on_create = on_create,
    .on_show = on_show,
    .on_hide = on_hide,
    .on_destroy = on_destroy,
    .on_event = on_event,
};
