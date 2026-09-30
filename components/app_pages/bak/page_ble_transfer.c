#include "page_ble_transfer.h"
#include "app_fonts.h"
#include "app_pages.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    lv_obj_t *status_label;
    lv_obj_t *url_label;
    lv_obj_t *progress_bar;
    lv_obj_t *progress_label;
    lv_obj_t *result_label;
} ble_transfer_ctx_t;

static ble_transfer_ctx_t *s_ctx = NULL;

static void back_cb(lv_event_t *e) {
    (void)e;
    if (app_pages_pm) {
        pm_pop(app_pages_pm);
    }
}

static void on_create(lv_obj_t *root, void *user_data) {
    (void)user_data;
    s_ctx = (ble_transfer_ctx_t *)calloc(1, sizeof(ble_transfer_ctx_t));

    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);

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
    lv_obj_add_event_cb(btn_back, back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, FONT_AWESOME_ANGLE_LEFT);
    lv_obj_set_style_text_font(lbl_back, APP_FONT_ICON, 0);
    lv_obj_set_style_text_color(lbl_back, lv_color_white(), 0);
    lv_obj_center(lbl_back);

    /* ── Title ── */
    lv_obj_t *title = lv_label_create(root);
    lv_label_set_text(title, "蓝牙传输");
    lv_obj_set_style_text_font(title, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 12);

    /* ── Separator line ── */
    lv_obj_t *sep = lv_obj_create(root);
    lv_obj_remove_style_all(sep);
    lv_obj_set_size(sep, LV_PCT(88), 1);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0x2A2A2A), 0);
    lv_obj_align(sep, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_clear_flag(sep, LV_OBJ_FLAG_SCROLLABLE);

    /* ── Status label: wrapping, dim when idle ── */
    s_ctx->status_label = lv_label_create(root);
    lv_label_set_text(s_ctx->status_label,
        "蓝牙未连接，请在“四博素材助手”小程序中连接!");
    lv_obj_set_style_text_font(s_ctx->status_label, APP_FONT_STATUS, 0);
    lv_obj_set_style_text_color(s_ctx->status_label, lv_color_hex(0x666666), 0);
    lv_obj_set_width(s_ctx->status_label, LV_PCT(85));
    lv_obj_align(s_ctx->status_label, LV_ALIGN_TOP_MID, 0, 48);
    lv_label_set_long_mode(s_ctx->status_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_ctx->status_label, LV_TEXT_ALIGN_CENTER, 0);

    /* ── Device label: dim, centered below status ── */
    s_ctx->url_label = lv_label_create(root);
    lv_label_set_text(s_ctx->url_label, "设备: DOIT_PSD");
    lv_obj_set_style_text_font(s_ctx->url_label, APP_FONT_STATUS, 0);
    lv_obj_set_style_text_color(s_ctx->url_label, lv_color_hex(0x555555), 0);
    lv_obj_align(s_ctx->url_label, LV_ALIGN_TOP_MID, 0, 108);
    lv_obj_set_style_text_align(s_ctx->url_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_ctx->url_label, LV_PCT(85));

    /* ── Progress label: "下载中 45%" ── */
    s_ctx->progress_label = lv_label_create(root);
    lv_label_set_text(s_ctx->progress_label, "");
    lv_obj_set_style_text_font(s_ctx->progress_label, APP_FONT_STATUS, 0);
    lv_obj_set_style_text_color(s_ctx->progress_label, lv_color_hex(0x88BBFF), 0);
    lv_obj_align(s_ctx->progress_label, LV_ALIGN_TOP_MID, 0, 132);
    lv_obj_add_flag(s_ctx->progress_label, LV_OBJ_FLAG_HIDDEN);

    /* ── Progress bar: 14px height, blue-to-cyan gradient indicator ── */
    s_ctx->progress_bar = lv_bar_create(root);
    lv_obj_set_size(s_ctx->progress_bar, LV_PCT(80), 14);
    lv_obj_align(s_ctx->progress_bar, LV_ALIGN_TOP_MID, 0, 158);
    lv_bar_set_range(s_ctx->progress_bar, 0, 100);
    lv_bar_set_value(s_ctx->progress_bar, 0, LV_ANIM_OFF);
    lv_obj_add_flag(s_ctx->progress_bar, LV_OBJ_FLAG_HIDDEN);

    /* Bar track: dark blue-gray, rounded */
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x1A1A2E),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(s_ctx->progress_bar, 7, LV_PART_MAIN);

    /* Indicator: blue-to-cyan gradient, rounded */
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x2255DD),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(s_ctx->progress_bar, lv_color_hex(0x44CCFF),
                                   LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(s_ctx->progress_bar, LV_GRAD_DIR_HOR,
                                 LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER,
                            LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_ctx->progress_bar, 7, LV_PART_INDICATOR);

    /* ── Result label: recolor enabled for colored indicator dot ── */
    s_ctx->result_label = lv_label_create(root);
    lv_label_set_text(s_ctx->result_label, "");
    lv_obj_set_style_text_font(s_ctx->result_label, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(s_ctx->result_label, lv_color_hex(0x44FF44), 0);
    lv_label_set_recolor(s_ctx->result_label, true);
    lv_obj_set_width(s_ctx->result_label, LV_PCT(85));
    lv_label_set_long_mode(s_ctx->result_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_ctx->result_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_ctx->result_label, LV_ALIGN_BOTTOM_MID, 0, -20);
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
            if (st->connected) {
                lv_label_set_text(s_ctx->status_label,
                    "蓝牙已连接，请在小程序中进行操作！");
                lv_obj_set_style_text_color(s_ctx->status_label,
                    lv_color_hex(0x44FF44), 0);
                lv_obj_set_style_text_color(s_ctx->url_label,
                    lv_color_hex(0x889999), 0);
            } else {
                lv_label_set_text(s_ctx->status_label,
                    "蓝牙未连接，请在“四博素材助手”小程序中连接!");
                lv_obj_set_style_text_color(s_ctx->status_label,
                    lv_color_hex(0x666666), 0);
                lv_obj_set_style_text_color(s_ctx->url_label,
                    lv_color_hex(0x555555), 0);
            }
        }
        break;

    case APP_EVT_VPG_DOWNLOAD_PROGRESS:
        if (data && data_len >= sizeof(app_vpg_dl_progress_t)) {
            const app_vpg_dl_progress_t *pr =
                (const app_vpg_dl_progress_t *)data;
            lv_obj_clear_flag(s_ctx->progress_bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_ctx->progress_label, LV_OBJ_FLAG_HIDDEN);
            lv_bar_set_value(s_ctx->progress_bar, pr->percent, LV_ANIM_OFF);

            char buf[32];
            if (pr->stage == 0) {
                snprintf(buf, sizeof(buf),
                    "下载中 %d%%", pr->percent);
            } else {
                snprintf(buf, sizeof(buf),
                    "保存中 %d%%", pr->percent);
            }
            lv_label_set_text(s_ctx->progress_label, buf);
            lv_obj_set_style_text_color(s_ctx->progress_label,
                lv_color_hex(0x88BBFF), 0);

            if (s_ctx->result_label) {
                lv_label_set_text(s_ctx->result_label, "");
            }
        }
        break;

    case APP_EVT_VPG_DOWNLOAD_DONE:
        if (data && data_len >= sizeof(app_vpg_dl_done_t)) {
            const app_vpg_dl_done_t *dn = (const app_vpg_dl_done_t *)data;
            if (dn->success) {
                lv_obj_set_style_text_color(s_ctx->result_label,
                    lv_color_hex(0x44FF44), 0);
                lv_label_set_text(s_ctx->result_label,
                    "#66FF66 ●# "
                    "下载成功!");
            } else {
                const char *msg;
                switch (dn->error_code) {
                    case 1: msg = "下载失败: 网络错误"; break;
                    case 2: msg = "下载失败: 连接超时"; break;
                    case 3: msg = "下载失败: 存储空间不足"; break;
                    case 4: msg = "下载失败: 内存不足"; break;
                    case 5: msg = "下载失败: HTTP错误"; break;
                    case 6: msg = "下载失败: 文件写入失败"; break;
                    case 7: msg = "下载已取消"; break;
                    default: msg = "下载失败"; break;
                }
                char rbuf[80];
                if (dn->error_code == 7) {
                    lv_obj_set_style_text_color(s_ctx->result_label,
                        lv_color_hex(0xFFBB44), 0);
                    snprintf(rbuf, sizeof(rbuf),
                        "#FFAA00 ●# %s", msg);
                } else {
                    lv_obj_set_style_text_color(s_ctx->result_label,
                        lv_color_hex(0xFF6666), 0);
                    snprintf(rbuf, sizeof(rbuf),
                        "#FF4444 ●# %s", msg);
                }
                lv_label_set_text(s_ctx->result_label, rbuf);
            }
            lv_obj_add_flag(s_ctx->progress_bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_ctx->progress_label, LV_OBJ_FLAG_HIDDEN);
        }
        break;

    default:
        break;
    }
}

const pm_page_cbs_t page_ble_transfer_cbs = {
    .on_create  = on_create,
    .on_show    = on_show,
    .on_hide    = on_hide,
    .on_destroy = on_destroy,
    .on_event   = on_event,
};
