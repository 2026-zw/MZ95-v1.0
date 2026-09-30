#include "page_lock_screen_settings.h"
#include "app_fonts.h"
#include "app_pages.h"
#include "lv_vpg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int app_lock_screen_style;

typedef struct {
    lv_obj_t *btn_weather;
    lv_obj_t *btn_vpg;
    lv_obj_t *ind_weather;
    lv_obj_t *ind_vpg;
    lv_obj_t *vpg_preview;
    lv_obj_t *status_label;
    lv_obj_t *progress_bar;
    lv_obj_t *progress_label;
} settings_ctx_t;

static settings_ctx_t *s_ctx = NULL;

static void update_selection(int style) {
    if (!s_ctx) return;

    lv_color_t sel_bg     = lv_color_hex(0x1C2A44);
    lv_color_t sel_border = lv_color_hex(0x4488FF);
    lv_color_t unsel_bg   = lv_color_hex(0x151515);
    lv_color_t unsel_border = lv_color_hex(0x333333);

    lv_obj_t *sel  = (style == APP_LOCK_STYLE_VPG) ? s_ctx->btn_vpg : s_ctx->btn_weather;
    lv_obj_t *unsel = (style == APP_LOCK_STYLE_VPG) ? s_ctx->btn_weather : s_ctx->btn_vpg;

    lv_obj_set_style_bg_color(sel, sel_bg, 0);
    lv_obj_set_style_border_color(sel, sel_border, 0);
    lv_obj_set_style_bg_color(unsel, unsel_bg, 0);
    lv_obj_set_style_border_color(unsel, unsel_border, 0);

    lv_obj_t *ind_on  = (style == APP_LOCK_STYLE_VPG) ? s_ctx->ind_vpg : s_ctx->ind_weather;
    lv_obj_t *ind_off = (style == APP_LOCK_STYLE_VPG) ? s_ctx->ind_weather : s_ctx->ind_vpg;
    lv_obj_clear_flag(ind_on, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ind_off, LV_OBJ_FLAG_HIDDEN);

    if (style == APP_LOCK_STYLE_VPG) {
        lv_obj_clear_flag(s_ctx->vpg_preview, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ctx->vpg_preview, LV_OBJ_FLAG_HIDDEN);
    }
}

static void btn_click_cb(lv_event_t *e) {
    int style = (int)(intptr_t)lv_event_get_user_data(e);

    if (style == 0xFF) {
        if (app_pages_pm) {
            pm_pop(app_pages_pm);
        }
        return;
    }

    if (style == 0xFE) {
        pm_send_action(app_pages_pm, APP_ACTION_INIT_BLE_VPG, NULL, 0);
        if (app_pages_pm && app_page(APP_PAGE_BLE_TRANSFER)) {
            pm_push(app_pages_pm, app_page(APP_PAGE_BLE_TRANSFER));
        }
        return;
    }

    if (style == app_lock_screen_style) return;

    app_lock_screen_style = style;
    update_selection(style);

    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_LOCK_SCREEN_STYLE,
                       &style, sizeof(style));
    }
}

static void on_create(lv_obj_t *root, void *user_data) {
    (void)user_data;
    s_ctx = (settings_ctx_t *)calloc(1, sizeof(settings_ctx_t));

    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);

    /* ── Top bar ─────────────────────────────────────────── */

    /* ── Back button: rounded pill with angle-left icon ── */
    lv_obj_t *btn_back = lv_obj_create(root);
    lv_obj_set_size(btn_back, 48, 32);
    lv_obj_set_pos(btn_back, 30, 6);
    lv_obj_set_style_bg_opa(btn_back, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(0x2A2A2A), 0);
    lv_obj_set_style_radius(btn_back, 16, 0);
    lv_obj_set_style_border_width(btn_back, 0, 0);
    lv_obj_set_style_shadow_width(btn_back, 0, 0);
    lv_obj_set_style_pad_all(btn_back, 0, 0);
    lv_obj_clear_flag(btn_back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn_back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn_back, btn_click_cb, LV_EVENT_CLICKED,
                        (void *)(intptr_t)0xFF);

    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, FONT_AWESOME_ANGLE_LEFT);
    lv_obj_set_style_text_font(lbl_back, APP_FONT_ICON, 0);
    lv_obj_set_style_text_color(lbl_back, lv_color_white(), 0);
    lv_obj_center(lbl_back);

    /* ── Title ── */
    lv_obj_t *title = lv_label_create(root);
    lv_label_set_text(title, "锁屏设置");
    lv_obj_set_style_text_font(title, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 12);

    /* ── BLE button: rounded pill ── */
    lv_obj_t *btn_ble = lv_obj_create(root);
    lv_obj_set_size(btn_ble, LV_PCT(88), 36);
    lv_obj_align(btn_ble, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_bg_opa(btn_ble, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn_ble, lv_color_hex(0x2A2A2A), 0);
    lv_obj_set_style_border_color(btn_ble, lv_color_hex(0x2A2A2A), 0);
    lv_obj_set_style_border_width(btn_ble, 0, 0);
    lv_obj_set_style_radius(btn_ble, 16, 0);
    lv_obj_set_style_shadow_width(btn_ble, 0, 0);
    lv_obj_set_style_pad_all(btn_ble, 0, 0);
    lv_obj_clear_flag(btn_ble, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn_ble, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn_ble, btn_click_cb, LV_EVENT_CLICKED,
                        (void *)(intptr_t)0xFE);
    /* BUG FIX: btn_ble is intentionally NOT stored in s_ctx.
     * Previously this line overwrote s_ctx->btn_weather, breaking
     * update_selection() which operates on btn_weather and btn_vpg. */

    lv_obj_t *lbl_ble = lv_label_create(btn_ble);
    lv_label_set_text(lbl_ble, "蓝牙传输");
    lv_obj_set_style_text_font(lbl_ble, APP_FONT_STATUS, 0);
    lv_obj_set_style_text_color(lbl_ble, lv_color_white(), 0);
    lv_obj_center(lbl_ble);

    /* ── Separator line ── */
    lv_obj_t *sep = lv_obj_create(root);
    lv_obj_remove_style_all(sep);
    lv_obj_set_size(sep, LV_PCT(88), 1);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0x2A2A2A), 0);
    lv_obj_align(sep, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_clear_flag(sep, LV_OBJ_FLAG_SCROLLABLE);

    /* ── Selection card: Weather ─────────────────────────── */

    lv_obj_t *btn_w = lv_obj_create(root);
    lv_obj_set_size(btn_w, LV_PCT(88), 66);
    lv_obj_align(btn_w, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_set_style_bg_opa(btn_w, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn_w, 2, 0);
    lv_obj_set_style_radius(btn_w, 12, 0);
    lv_obj_set_style_pad_all(btn_w, 6, 0);
    lv_obj_clear_flag(btn_w, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn_w, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn_w, btn_click_cb, LV_EVENT_CLICKED,
                        (void *)(intptr_t)APP_LOCK_STYLE_WEATHER);
    s_ctx->btn_weather = btn_w;

    s_ctx->ind_weather = lv_obj_create(btn_w);
    lv_obj_set_size(s_ctx->ind_weather, 10, 10);
    lv_obj_align(s_ctx->ind_weather, LV_ALIGN_TOP_LEFT, 2, 8);
    lv_obj_set_style_bg_opa(s_ctx->ind_weather, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_ctx->ind_weather, lv_color_hex(0x4488FF), 0);
    lv_obj_set_style_radius(s_ctx->ind_weather, 5, 0);
    lv_obj_set_style_border_width(s_ctx->ind_weather, 0, 0);
    lv_obj_clear_flag(s_ctx->ind_weather, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ctx->ind_weather, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *lbl_w = lv_label_create(btn_w);
    lv_label_set_text(lbl_w, "天气锁屏");
    lv_obj_set_style_text_font(lbl_w, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(lbl_w, lv_color_white(), 0);
    lv_obj_align(lbl_w, LV_ALIGN_TOP_LEFT, 16, 2);

    lv_obj_t *sub_w = lv_label_create(btn_w);
    lv_label_set_text(sub_w, "显示天气和时间信息");
    lv_obj_set_style_text_font(sub_w, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(sub_w, lv_color_hex(0x777788), 0);
    lv_obj_align(sub_w, LV_ALIGN_BOTTOM_LEFT, 16, 0);

    /* ── Selection card: VPG ─────────────────────────────── */

    lv_obj_t *btn_v = lv_obj_create(root);
    lv_obj_set_size(btn_v, LV_PCT(88), 66);
    lv_obj_align_to(btn_v, btn_w, LV_ALIGN_OUT_BOTTOM_MID, 0, 6);
    lv_obj_set_style_bg_opa(btn_v, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn_v, 2, 0);
    lv_obj_set_style_radius(btn_v, 12, 0);
    lv_obj_set_style_pad_all(btn_v, 6, 0);
    lv_obj_clear_flag(btn_v, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn_v, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn_v, btn_click_cb, LV_EVENT_CLICKED,
                        (void *)(intptr_t)APP_LOCK_STYLE_VPG);
    s_ctx->btn_vpg = btn_v;

    s_ctx->ind_vpg = lv_obj_create(btn_v);
    lv_obj_set_size(s_ctx->ind_vpg, 10, 10);
    lv_obj_align(s_ctx->ind_vpg, LV_ALIGN_TOP_LEFT, 2, 8);
    lv_obj_set_style_bg_opa(s_ctx->ind_vpg, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_ctx->ind_vpg, lv_color_hex(0x4488FF), 0);
    lv_obj_set_style_radius(s_ctx->ind_vpg, 5, 0);
    lv_obj_set_style_border_width(s_ctx->ind_vpg, 0, 0);
    lv_obj_clear_flag(s_ctx->ind_vpg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ctx->ind_vpg, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *lbl_v = lv_label_create(btn_v);
    lv_label_set_text(lbl_v, "动图锁屏");
    lv_obj_set_style_text_font(lbl_v, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(lbl_v, lv_color_white(), 0);
    lv_obj_align(lbl_v, LV_ALIGN_TOP_LEFT, 16, 2);

    lv_obj_t *sub_v = lv_label_create(btn_v);
    lv_label_set_text(sub_v, "自定义图片或动图");
    lv_obj_set_style_text_font(sub_v, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(sub_v, lv_color_hex(0x777788), 0);
    lv_obj_align(sub_v, LV_ALIGN_BOTTOM_LEFT, 16, 0);

    /* ── VPG preview (visible when VPG selected) ─────────── */

    s_ctx->vpg_preview = lv_vpg_create(root);
    lv_obj_set_size(s_ctx->vpg_preview, 80, 80);
    lv_obj_align_to(s_ctx->vpg_preview, btn_v, LV_ALIGN_OUT_BOTTOM_MID, 0, 4);
    lv_obj_add_flag(s_ctx->vpg_preview, LV_OBJ_FLAG_HIDDEN);

    /* ── BLE status & download progress (hidden by default) ─ */

    s_ctx->status_label = lv_label_create(root);
    lv_label_set_text(s_ctx->status_label, "");
    lv_obj_set_style_text_font(s_ctx->status_label, APP_FONT_STATUS, 0);
    lv_obj_set_style_text_color(s_ctx->status_label, lv_color_hex(0x888888), 0);
    lv_obj_set_width(s_ctx->status_label, LV_PCT(88));
    lv_obj_align(s_ctx->status_label, LV_ALIGN_TOP_MID, 0, 162);
    lv_label_set_long_mode(s_ctx->status_label, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(s_ctx->status_label, LV_OBJ_FLAG_HIDDEN);

    s_ctx->progress_label = lv_label_create(root);
    lv_label_set_text(s_ctx->progress_label, "0%");
    lv_obj_set_style_text_font(s_ctx->progress_label, APP_FONT_STATUS, 0);
    lv_obj_set_style_text_color(s_ctx->progress_label, lv_color_white(), 0);
    lv_obj_align(s_ctx->progress_label, LV_ALIGN_TOP_MID, 0, 198);
    lv_obj_add_flag(s_ctx->progress_label, LV_OBJ_FLAG_HIDDEN);

    s_ctx->progress_bar = lv_bar_create(root);
    lv_obj_set_size(s_ctx->progress_bar, LV_PCT(70), 10);
    lv_obj_align(s_ctx->progress_bar, LV_ALIGN_TOP_MID, 0, 216);
    lv_bar_set_range(s_ctx->progress_bar, 0, 100);
    lv_bar_set_value(s_ctx->progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x222222),
                              LV_PART_MAIN);
    lv_obj_set_style_radius(s_ctx->progress_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER,
                            LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x4488FF),
                              LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_ctx->progress_bar, 5, LV_PART_INDICATOR);
    lv_obj_add_flag(s_ctx->progress_bar, LV_OBJ_FLAG_HIDDEN);

    update_selection(app_lock_screen_style);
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
}

static void on_event(lv_obj_t *root, int event_id, const void *data,
                     size_t data_len, void *user_data) {
    (void)root;
    (void)user_data;

    if (!s_ctx) return;

    switch (event_id) {
    case APP_EVT_BLE_STATUS:
        if (data && data_len >= sizeof(app_ble_status_t)) {
            const app_ble_status_t *st = (const app_ble_status_t *)data;
            char buf[64];
            if (st->connected) {
                snprintf(buf, sizeof(buf), "蓝牙已连接");
                lv_obj_set_style_text_color(s_ctx->status_label,
                                            lv_color_hex(0x44FF44), 0);
            } else if (st->advertising) {
                snprintf(buf, sizeof(buf), "蓝牙广播中");
                lv_obj_set_style_text_color(s_ctx->status_label,
                                            lv_color_hex(0xFFFF44), 0);
            } else {
                snprintf(buf, sizeof(buf), "蓝牙未连接");
                lv_obj_set_style_text_color(s_ctx->status_label,
                                            lv_color_hex(0x888888), 0);
            }
            lv_label_set_text(s_ctx->status_label, buf);
            lv_obj_clear_flag(s_ctx->status_label, LV_OBJ_FLAG_HIDDEN);
        }
        break;

    case APP_EVT_VPG_DOWNLOAD_PROGRESS:
        if (data && data_len >= sizeof(app_vpg_dl_progress_t)) {
            const app_vpg_dl_progress_t *pr = (const app_vpg_dl_progress_t *)data;
            lv_bar_set_value(s_ctx->progress_bar, pr->percent, LV_ANIM_OFF);
            lv_obj_clear_flag(s_ctx->progress_bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_ctx->progress_label, LV_OBJ_FLAG_HIDDEN);
            char buf[16];
            snprintf(buf, sizeof(buf), "%d%%", pr->percent);
            lv_label_set_text(s_ctx->progress_label, buf);
        }
        break;

    case APP_EVT_VPG_DOWNLOAD_DONE:
        if (data && data_len >= sizeof(app_vpg_dl_done_t)) {
            const app_vpg_dl_done_t *dn = (const app_vpg_dl_done_t *)data;
            if (dn->success) {
                lv_label_set_text(s_ctx->status_label, "下载成功!");
                lv_obj_set_style_text_color(s_ctx->status_label,
                                            lv_color_hex(0x44FF44), 0);
            } else {
                lv_label_set_text(s_ctx->status_label, "下载失败");
                lv_obj_set_style_text_color(s_ctx->status_label,
                                            lv_color_hex(0xFF4444), 0);
            }
            lv_obj_clear_flag(s_ctx->status_label, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_ctx->progress_bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_ctx->progress_label, LV_OBJ_FLAG_HIDDEN);
        }
        break;

    default:
        break;
    }
}

const pm_page_cbs_t page_lock_screen_settings_cbs = {
    .on_create  = on_create,
    .on_show    = on_show,
    .on_hide    = on_hide,
    .on_destroy = on_destroy,
    .on_event   = on_event,
};
