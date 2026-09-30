#include "page_wifi_config.h"
#include "app_fonts.h"
#include "app_pages.h"
#include "lvgl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const lv_image_dsc_t qrcode_sibo;

#ifdef CONFIG_WIFI_CONFIG_SHOW_QRCODE
// AP 配网时显示的二维码图片（源文件 assets/images/qrcode/ap_config_qrcode.png，
// 由 scripts/Image_Converter/LVGLImage.py 转成 ap_config_qrcode.c）
extern const lv_image_dsc_t ap_config_qrcode;
#endif

static char s_ssid[64] = "";

typedef struct {
  lv_obj_t *hint_label;
  lv_obj_t *ripple_layer;
} wifi_config_ctx_t;

static wifi_config_ctx_t *s_ctx = NULL;

static void ripple_opa_cb(void *var, int32_t v) {
  lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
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

#ifdef CONFIG_WIFI_CONFIG_SHOW_QRCODE
  // 原来的「请打开手机wifi连接以下热点进行配网：zuowei-xxxx」文字提示先注释掉，
  // 改成整屏显示二维码图片（160x160，正好铺满）。
  lv_obj_t *qr = lv_image_create(root);
  lv_image_set_src(qr, &ap_config_qrcode);
  lv_obj_align(qr, LV_ALIGN_CENTER, 0, 0);
  lv_obj_clear_flag(qr, LV_OBJ_FLAG_SCROLLABLE);
#else
  s_ctx->hint_label = lv_label_create(root);
  lv_label_set_text(s_ctx->hint_label, "请打开手机wifi连接以下热点进行配网：");
  lv_obj_set_style_text_font(s_ctx->hint_label, APP_FONT_HINT, 0);
  lv_obj_set_style_text_color(s_ctx->hint_label, lv_color_hex(0xAAAAAA), 0);
  lv_label_set_long_mode(s_ctx->hint_label, LV_LABEL_LONG_WRAP);
  lv_label_set_recolor(s_ctx->hint_label, true);
  lv_obj_set_width(s_ctx->hint_label, LV_PCT(85));
  lv_obj_set_style_text_align(s_ctx->hint_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_ctx->hint_label, LV_ALIGN_TOP_MID, 0, 12);
#endif

  s_ctx->ripple_layer = lv_obj_create(root);
  lv_obj_remove_style_all(s_ctx->ripple_layer);
  lv_obj_set_size(s_ctx->ripple_layer, LV_PCT(100), LV_PCT(100));
  lv_obj_set_pos(s_ctx->ripple_layer, 0, 0);
  lv_obj_clear_flag(s_ctx->ripple_layer, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_ctx->ripple_layer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_ctx->ripple_layer, root_click_cb, LV_EVENT_CLICKED,
                      NULL);
}

static void update_hint_text(void) {
#ifdef CONFIG_WIFI_CONFIG_SHOW_QRCODE
  // 二维码模式下不显示 SSID 文字（原文字提示代码保留在下面的 #else 里）
  (void)s_ssid;
#else
  if (!s_ctx) return;
  if (s_ssid[0] != '\0') {
    char buf[128];
    snprintf(buf, sizeof(buf), "请打开手机wifi连接以下热点进行配网：\n#4488FF %s#", s_ssid);
    lv_label_set_text(s_ctx->hint_label, buf);
  } else {
    lv_label_set_text(s_ctx->hint_label, "请打开手机wifi连接以下热点进行配网：");
  }
#endif
}

static void on_show(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
}

static void on_hide(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
}

static void on_destroy(lv_obj_t *root, void *user_data) {
  (void)root;
  (void)user_data;
  if (s_ctx) { free(s_ctx); s_ctx = NULL; }
  s_ssid[0] = '\0';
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
      snprintf(s_ssid, sizeof(s_ssid), "%s", evt->ssid);
      update_hint_text();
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
