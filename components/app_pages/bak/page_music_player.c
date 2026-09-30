#include "page_music_player.h"
#include "app_fonts.h"
#include "app_pages.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    lv_obj_t *title_label;
    lv_obj_t *lyric_label;
    lv_obj_t *progress_bar;
    lv_obj_t *time_current;
    lv_obj_t *time_total;
    lv_obj_t *btn_pause;
    lv_obj_t *lbl_pause;
    bool playing;
} music_player_ctx_t;

static music_player_ctx_t *s_ctx = NULL;

static void format_time(int seconds, char *buf, size_t len) {
    int m = seconds / 60;
    int s = seconds % 60;
    snprintf(buf, len, "%d:%02d", m, s);
}

static void back_cb(lv_event_t *e) {
    (void)e;
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_MUSIC_EXIT, NULL, 0);
    }
}

static void prev_cb(lv_event_t *e) {
    (void)e;
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_MUSIC_PREV, NULL, 0);
    }
}

static void pause_cb(lv_event_t *e) {
    (void)e;
    if (!s_ctx) return;
    s_ctx->playing = !s_ctx->playing;
    lv_label_set_text(s_ctx->lbl_pause,
                      s_ctx->playing ? FONT_AWESOME_PAUSE : FONT_AWESOME_PLAY);
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_MUSIC_TOGGLE, NULL, 0);
    }
}

static void stop_cb(lv_event_t *e) {
    (void)e;
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_MUSIC_EXIT, NULL, 0);
    }
}

static void next_cb(lv_event_t *e) {
    (void)e;
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_MUSIC_NEXT, NULL, 0);
    }
}

static lv_obj_t *create_icon_btn(lv_obj_t *parent, const char *symbol,
                                  int32_t w, int32_t h, lv_color_t bg,
                                  lv_color_t fg, lv_event_cb_t cb) {
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, bg, 0);
    lv_obj_set_style_radius(btn, h / 2, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, symbol);
    lv_obj_set_style_text_font(lbl, APP_FONT_ICON, 0);
    lv_obj_set_style_text_color(lbl, fg, 0);
    lv_obj_center(lbl);
    return btn;
}

static void on_create(lv_obj_t *root, void *user_data) {
    (void)user_data;
    s_ctx = (music_player_ctx_t *)calloc(1, sizeof(music_player_ctx_t));
    s_ctx->playing = true;

    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0A0A1A), 0);

    lv_obj_t *btn_back = lv_obj_create(root);
    lv_obj_set_size(btn_back, 44, 28);
    lv_obj_set_pos(btn_back, 30, 5);
    lv_obj_set_style_bg_opa(btn_back, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(0x1A1A2E), 0);
    lv_obj_set_style_radius(btn_back, 14, 0);
    lv_obj_set_style_border_width(btn_back, 0, 0);
    lv_obj_set_style_shadow_width(btn_back, 0, 0);
    lv_obj_set_style_pad_all(btn_back, 0, 0);
    lv_obj_clear_flag(btn_back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn_back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn_back, back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, FONT_AWESOME_ANGLE_LEFT);
    lv_obj_set_style_text_font(lbl_back, APP_FONT_ICON, 0);
    lv_obj_set_style_text_color(lbl_back, lv_color_hex(0x8899BB), 0);
    lv_obj_center(lbl_back);

    create_icon_btn(root, FONT_AWESOME_XMARK,
        36, 28, lv_color_hex(0x2A1520), lv_color_hex(0xFF6666), stop_cb);
    lv_obj_t *btn_stop = lv_obj_get_child(root, lv_obj_get_child_cnt(root) - 1);
    lv_obj_set_pos(btn_stop, LV_HOR_RES - 30 - 36, 5);
    lv_obj_set_style_radius(btn_stop, 14, 0);

    lv_obj_t *title = lv_label_create(root);
    lv_label_set_text(title, "蓝牙音乐");
    lv_obj_set_style_text_font(title, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x8899BB), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t *icon = lv_label_create(root);
    lv_label_set_text(icon, FONT_AWESOME_HEADPHONES);
    lv_obj_set_style_text_font(icon, APP_FONT_ICON, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(0x4488FF), 0);
    lv_obj_set_pos(icon, 16, 40);

    s_ctx->title_label = lv_label_create(root);
    lv_label_set_text(s_ctx->title_label, "");
    lv_label_set_long_mode(s_ctx->title_label, LV_LABEL_LONG_SCROLL);
    lv_obj_set_style_text_font(s_ctx->title_label, APP_FONT_TITLE, 0);
    lv_obj_set_style_text_color(s_ctx->title_label, lv_color_white(), 0);
    lv_obj_set_width(s_ctx->title_label, LV_HOR_RES - 56);
    lv_obj_set_pos(s_ctx->title_label, 42, 40);

    lv_obj_t *lyric_box = lv_obj_create(root);
    lv_obj_remove_style_all(lyric_box);
    lv_obj_set_size(lyric_box, LV_PCT(88), 74);
    lv_obj_set_pos(lyric_box, (296 * 12) / 200, 64);
    lv_obj_clear_flag(lyric_box, LV_OBJ_FLAG_SCROLLABLE);

    s_ctx->lyric_label = lv_label_create(lyric_box);
    lv_label_set_text(s_ctx->lyric_label, "");
    lv_label_set_long_mode(s_ctx->lyric_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(s_ctx->lyric_label, APP_FONT_CHAT, 0);
    lv_obj_set_style_text_color(s_ctx->lyric_label, lv_color_hex(0x99AABB), 0);
    lv_obj_set_style_text_align(s_ctx->lyric_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_ctx->lyric_label, LV_PCT(100));
    lv_obj_center(s_ctx->lyric_label);

    s_ctx->time_current = lv_label_create(root);
    lv_label_set_text(s_ctx->time_current, "0:00");
    lv_obj_set_style_text_font(s_ctx->time_current, APP_FONT_SMALL, 0);
    lv_obj_set_style_text_color(s_ctx->time_current, lv_color_hex(0x667788), 0);
    lv_obj_set_pos(s_ctx->time_current, 30, 144);

    s_ctx->time_total = lv_label_create(root);
    lv_label_set_text(s_ctx->time_total, "0:00");
    lv_obj_set_style_text_font(s_ctx->time_total, APP_FONT_SMALL, 0);
    lv_obj_set_style_text_color(s_ctx->time_total, lv_color_hex(0x667788), 0);
    lv_obj_align(s_ctx->time_total, LV_ALIGN_TOP_RIGHT, -30, 144);

    s_ctx->progress_bar = lv_bar_create(root);
    lv_obj_set_size(s_ctx->progress_bar, LV_HOR_RES - 60, 4);
    lv_obj_set_pos(s_ctx->progress_bar, 30, 166);
    lv_bar_set_range(s_ctx->progress_bar, 0, 1);
    lv_bar_set_value(s_ctx->progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x1A1A2E), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(s_ctx->progress_bar, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x4488FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(s_ctx->progress_bar, lv_color_hex(0x44CCFF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(s_ctx->progress_bar, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_ctx->progress_bar, 2, LV_PART_INDICATOR);

    lv_obj_t *ctrl_row = lv_obj_create(root);
    lv_obj_remove_style_all(ctrl_row);
    lv_obj_set_size(ctrl_row, LV_HOR_RES - 32, 56);
    lv_obj_set_pos(ctrl_row, 16, 180);
    lv_obj_set_flex_flow(ctrl_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ctrl_row, LV_FLEX_ALIGN_SPACE_EVENLY,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(ctrl_row, LV_OBJ_FLAG_SCROLLABLE);

    create_icon_btn(ctrl_row, FONT_AWESOME_BACKWARD_STEP,
        42, 42, lv_color_hex(0x1A1A2E), lv_color_hex(0x8899BB), prev_cb);

    s_ctx->btn_pause = create_icon_btn(ctrl_row, FONT_AWESOME_PAUSE,
        52, 52, lv_color_hex(0x2255DD), lv_color_white(), pause_cb);
    s_ctx->lbl_pause = lv_obj_get_child(s_ctx->btn_pause, 0);

    create_icon_btn(ctrl_row, FONT_AWESOME_FORWARD_STEP,
        42, 42, lv_color_hex(0x1A1A2E), lv_color_hex(0x8899BB), next_cb);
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
    case APP_EVT_MUSIC_TITLE:
        if (data && data_len > 0) {
            lv_label_set_text(s_ctx->title_label, (const char *)data);
        }
        break;

    case APP_EVT_MUSIC_LYRIC:
        if (data && data_len > 0) {
            lv_label_set_text(s_ctx->lyric_label, (const char *)data);
        }
        break;

    case APP_EVT_MUSIC_PROGRESS:
        if (data && data_len >= sizeof(app_music_progress_t)) {
            const app_music_progress_t *mp = (const app_music_progress_t *)data;
            char buf[16];
            format_time(mp->current, buf, sizeof(buf));
            lv_label_set_text(s_ctx->time_current, buf);
            format_time(mp->total, buf, sizeof(buf));
            lv_label_set_text(s_ctx->time_total, buf);
            lv_bar_set_range(s_ctx->progress_bar, 0, mp->total > 0 ? mp->total : 1);
            lv_bar_set_value(s_ctx->progress_bar, mp->current, LV_ANIM_OFF);
        }
        break;

    case APP_EVT_MUSIC_PLAY_STATE:
        if (data && data_len >= sizeof(app_music_state_t)) {
            const app_music_state_t *ms = (const app_music_state_t *)data;
            s_ctx->playing = ms->playing;
            lv_label_set_text(s_ctx->lbl_pause,
                              s_ctx->playing ? FONT_AWESOME_PAUSE : FONT_AWESOME_PLAY);
        }
        break;

    default:
        break;
    }
}

const pm_page_cbs_t page_music_player_cbs = {
    .on_create  = on_create,
    .on_show    = on_show,
    .on_hide    = on_hide,
    .on_destroy = on_destroy,
    .on_event   = on_event,
};
