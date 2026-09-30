#include "page_chat_vpg.h"
#include "app_fonts.h"
#include "app_pages.h"
#include "lv_vpg.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

extern const lv_image_dsc_t vpg_lxh_neutral;
extern const lv_image_dsc_t vpg_lxh_happy;
extern const lv_image_dsc_t vpg_lxh_sad;
extern const lv_image_dsc_t vpg_lxh_angry;
extern const lv_image_dsc_t vpg_lxh_shocked;
extern const lv_image_dsc_t vpg_lxh_think;

static void chat_scroll_cb(void *var, int32_t v) {
    lv_obj_scroll_to_y((lv_obj_t *)var, (lv_coord_t)v, LV_ANIM_OFF);
}

typedef struct {
    lv_obj_t *status_bar;
    lv_obj_t *status_net_label;
    lv_obj_t *status_text_label;
    lv_obj_t *emoji_vpg;
    lv_obj_t *chat_label;
    lv_obj_t *progress_bar;
    lv_obj_t *progress_left;
    lv_obj_t *progress_right;
    // lv_obj_t *state_dots[3];
    lv_obj_t *gesture_area;
    lv_point_t press_start;
    int current_state;
} chat_vpg_ctx_t;

static chat_vpg_ctx_t *s_ctx = NULL;

static void start_chat_scroll(void) {
    if (!s_ctx) return;
    lv_anim_delete(s_ctx->chat_label, chat_scroll_cb);
    lv_obj_scroll_to_y(s_ctx->chat_label, 0, LV_ANIM_OFF);

    lv_coord_t scroll_h = lv_obj_get_scroll_top(s_ctx->chat_label)
                        + lv_obj_get_scroll_bottom(s_ctx->chat_label);
    if (scroll_h <= 0) return;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_ctx->chat_label);
    lv_anim_set_exec_cb(&a, chat_scroll_cb);
    lv_anim_set_values(&a, 0, scroll_h);
    lv_anim_set_duration(&a, scroll_h * 50);
    lv_anim_set_playback_time(&a, scroll_h * 50);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void stop_chat_scroll(void) {
    if (!s_ctx) return;
    lv_anim_delete(s_ctx->chat_label, chat_scroll_cb);
}

typedef struct {
    const char *name;
    const lv_image_dsc_t *vpg;
} emotion_map_t;

static const emotion_map_t s_emotion_map[] = {
    {"neutral",    &vpg_lxh_neutral},
    {"happy",      &vpg_lxh_happy},
    {"laughing",   &vpg_lxh_happy},
    {"sad",        &vpg_lxh_sad},
    {"angry",      &vpg_lxh_angry},
    {"crying",     &vpg_lxh_sad},
    {"loving",     &vpg_lxh_happy},
    {"surprised",  &vpg_lxh_shocked},
    {"shocked",    &vpg_lxh_shocked},
    {"thinking",   &vpg_lxh_think},
    {"cool",       &vpg_lxh_neutral},
    {"sleepy",     &vpg_lxh_neutral},
    {"winking",    &vpg_lxh_happy},
    {"confused",   &vpg_lxh_think},
    {"funny",      &vpg_lxh_happy},
    {"embarrassed",&vpg_lxh_neutral},
    {"relaxed",    &vpg_lxh_neutral},
    {"delicious",  &vpg_lxh_happy},
    {"kissy",      &vpg_lxh_happy},
    {"confident",  &vpg_lxh_neutral},
    {"silly",      &vpg_lxh_happy},
};
#define EMOTION_MAP_SIZE (sizeof(s_emotion_map) / sizeof(s_emotion_map[0]))

// static void dot_pulse_cb(void *var, int32_t v)
// {
//     lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
// }

// static void dot_wave_cb(void *var, int32_t v)
// {
//     lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
// }

// static void stop_dot_anims(void)
// {
//     if (!s_ctx) return;
//     for (int i = 0; i < 3; i++) {
//         lv_anim_delete(s_ctx->state_dots[i], dot_pulse_cb);
//         lv_anim_delete(s_ctx->state_dots[i], dot_wave_cb);
//     }
// }

// static void set_dots_color(lv_color_t color)
// {
//     if (!s_ctx) return;
//     for (int i = 0; i < 3; i++) {
//         lv_obj_set_style_bg_color(s_ctx->state_dots[i], color, 0);
//     }
// }

// static void set_dots_opa(lv_opa_t opa)
// {
//     if (!s_ctx) return;
//     for (int i = 0; i < 3; i++) {
//         lv_obj_set_style_opa(s_ctx->state_dots[i], opa, 0);
//     }
// }

// static void start_idle_dots(void)
// {
//     stop_dot_anims();
//     set_dots_color(lv_color_hex(0x444444));
//     set_dots_opa(LV_OPA_COVER);
// }

// static void start_connecting_dots(void)
// {
//     stop_dot_anims();
//     set_dots_color(lv_color_hex(0xFFCC00));
//     set_dots_opa(LV_OPA_COVER);
// }

// static void start_listening_dots(void)
// {
//     stop_dot_anims();
//     set_dots_color(lv_color_hex(0x4488FF));
//     for (int i = 0; i < 3; i++) {
//         lv_anim_t a;
//         lv_anim_init(&a);
//         lv_anim_set_var(&a, s_ctx->state_dots[i]);
//         lv_anim_set_values(&a, 40, 255);
//         lv_anim_set_time(&a, 600);
//         lv_anim_set_exec_cb(&a, dot_pulse_cb);
//         lv_anim_set_playback_time(&a, 600);
//         lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
//         lv_anim_start(&a);
//     }
// }

// static void start_speaking_dots(void)
// {
//     stop_dot_anims();
//     set_dots_color(lv_color_hex(0x44FF88));
//     for (int i = 0; i < 3; i++) {
//         lv_anim_t a;
//         lv_anim_init(&a);
//         lv_anim_set_var(&a, s_ctx->state_dots[i]);
//         lv_anim_set_values(&a, 40, 255);
//         lv_anim_set_time(&a, 300);
//         lv_anim_set_exec_cb(&a, dot_wave_cb);
//         lv_anim_set_playback_time(&a, 300);
//         lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
//         lv_anim_set_delay(&a, i * 200);
//         lv_anim_start(&a);
//     }
// }

static void format_time(int seconds, char *buf, size_t len)
{
    int m = seconds / 60;
    int s = seconds % 60;
    snprintf(buf, len, "%02d:%02d", m, s);
}

static void gesture_event_cb(lv_event_t *e)
{
    if (!s_ctx) return;

    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_indev_active();
        if (indev) {
            lv_point_t point;
            lv_indev_get_point(indev, &point);
            s_ctx->press_start = point;
        }
    } else if (code == LV_EVENT_RELEASED) {
        lv_indev_t *indev = lv_indev_active();
        if (indev) {
            lv_point_t point;
            lv_indev_get_point(indev, &point);
            int32_t dy = point.y - s_ctx->press_start.y;
            if (dy > 48 && app_pages_pm) {
                const app_display_state_t *ds = app_get_display_state();
                pm_push_with_data(app_pages_pm, app_page(APP_PAGE_LOCK_SCREEN),
                                  ds, sizeof(*ds));
            }
        }
    }
}

static void vpg_click_cb(lv_event_t *e) {
    (void)e;
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_CHAT_TOGGLE, NULL, 0);
    }
}

static void on_create(lv_obj_t *root, void *user_data)
{
    (void)user_data;

    s_ctx = (chat_vpg_ctx_t *)calloc(1, sizeof(chat_vpg_ctx_t));

    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);

    s_ctx->emoji_vpg = lv_vpg_create(root);
    lv_vpg_set_src(s_ctx->emoji_vpg, &vpg_lxh_neutral);
    lv_obj_set_size(s_ctx->emoji_vpg, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(s_ctx->emoji_vpg, 0, 0);
    lv_obj_clear_flag(s_ctx->emoji_vpg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ctx->emoji_vpg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ctx->emoji_vpg, vpg_click_cb, LV_EVENT_CLICKED, NULL);

    s_ctx->status_bar = lv_obj_create(root);
    lv_obj_set_size(s_ctx->status_bar, lv_pct(100), 28);
    lv_obj_set_pos(s_ctx->status_bar, 0, 0);
    lv_obj_set_style_bg_opa(s_ctx->status_bar, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(s_ctx->status_bar, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(s_ctx->status_bar, 0, 0);
    lv_obj_set_style_radius(s_ctx->status_bar, 0, 0);
    lv_obj_set_style_pad_hor(s_ctx->status_bar, 8, 0);
    lv_obj_set_style_pad_ver(s_ctx->status_bar, 0, 0);
    lv_obj_set_style_pad_left(s_ctx->status_bar, 30, 0);
    lv_obj_set_style_pad_right(s_ctx->status_bar, 30, 0);
    // lv_obj_set_flex_flow(s_ctx->status_bar, LV_FLEX_FLOW_ROW);
    // lv_obj_set_flex_align(s_ctx->status_bar, LV_FLEX_ALIGN_SPACE_BETWEEN,
    //                       LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(s_ctx->status_bar, LV_OBJ_FLAG_SCROLLABLE);

    s_ctx->status_net_label = lv_label_create(s_ctx->status_bar);
    lv_label_set_text(s_ctx->status_net_label, FONT_AWESOME_WIFI);
    lv_obj_set_style_text_font(s_ctx->status_net_label, APP_FONT_ICON, 0);
    lv_obj_set_style_text_color(s_ctx->status_net_label, lv_color_hex(0xCCCCCC), 0);
    lv_obj_align(s_ctx->status_net_label, LV_ALIGN_LEFT_MID, 0, 0);

    s_ctx->status_text_label = lv_label_create(s_ctx->status_bar);
    lv_label_set_text(s_ctx->status_text_label, "待命");
    lv_label_set_long_mode(s_ctx->status_text_label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(s_ctx->status_text_label, APP_FONT_STATUS, 0);
    lv_obj_set_style_text_color(s_ctx->status_text_label, lv_color_hex(0xCCCCCC), 0);
    // lv_obj_set_flex_grow(s_ctx->status_text_label, 1);
    // lv_obj_set_style_pad_hor(s_ctx->status_text_label, 8, 0);
    lv_obj_align(s_ctx->status_text_label, LV_ALIGN_CENTER, 0, 0);

    s_ctx->chat_label = lv_label_create(root);
    lv_label_set_text(s_ctx->chat_label, "");
    lv_label_set_long_mode(s_ctx->chat_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(s_ctx->chat_label, APP_FONT_CHAT, 0);
    lv_obj_set_style_text_color(s_ctx->chat_label, lv_color_white(), 0);
    lv_obj_set_style_text_align(s_ctx->chat_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_max_height(s_ctx->chat_label, 80, 0);
    lv_obj_set_width(s_ctx->chat_label, LV_HOR_RES - 40);
    lv_obj_align(s_ctx->chat_label, LV_ALIGN_CENTER, 0, 78);
    lv_obj_add_flag(s_ctx->chat_label, LV_OBJ_FLAG_SCROLLABLE);

    // for (int i = 0; i < 3; i++) {
    //     s_ctx->state_dots[i] = lv_obj_create(root);
    //     lv_obj_set_size(s_ctx->state_dots[i], 6, 6);
    //     lv_obj_set_style_bg_opa(s_ctx->state_dots[i], LV_OPA_COVER, 0);
    //     lv_obj_set_style_bg_color(s_ctx->state_dots[i], lv_color_hex(0x444444), 0);
    //     lv_obj_set_style_radius(s_ctx->state_dots[i], LV_RADIUS_CIRCLE, 0);
    //     lv_obj_set_style_border_width(s_ctx->state_dots[i], 0, 0);
    //     lv_obj_clear_flag(s_ctx->state_dots[i], LV_OBJ_FLAG_SCROLLABLE);
    //     lv_obj_align(s_ctx->state_dots[i], LV_ALIGN_BOTTOM_MID, (i - 1) * 20, -30);
    // }

    s_ctx->progress_bar = lv_bar_create(root);
    lv_obj_set_size(s_ctx->progress_bar, 120, 6);
    lv_obj_align(s_ctx->progress_bar, LV_ALIGN_BOTTOM_MID, 0, -60);
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x333333), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ctx->progress_bar, lv_color_hex(0x4488FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_ctx->progress_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_add_flag(s_ctx->progress_bar, LV_OBJ_FLAG_HIDDEN);

    s_ctx->progress_left = lv_label_create(root);
    lv_label_set_text(s_ctx->progress_left, "00:00");
    lv_obj_set_style_text_font(s_ctx->progress_left, APP_FONT_SMALL, 0);
    lv_obj_set_style_text_color(s_ctx->progress_left, lv_color_hex(0x888888), 0);
    lv_obj_align_to(s_ctx->progress_left, s_ctx->progress_bar, LV_ALIGN_OUT_LEFT_MID, -4, 0);
    lv_obj_add_flag(s_ctx->progress_left, LV_OBJ_FLAG_HIDDEN);

    s_ctx->progress_right = lv_label_create(root);
    lv_label_set_text(s_ctx->progress_right, "00:00");
    lv_obj_set_style_text_font(s_ctx->progress_right, APP_FONT_SMALL, 0);
    lv_obj_set_style_text_color(s_ctx->progress_right, lv_color_hex(0x888888), 0);
    lv_obj_align_to(s_ctx->progress_right, s_ctx->progress_bar, LV_ALIGN_OUT_RIGHT_MID, 4, 0);
    lv_obj_add_flag(s_ctx->progress_right, LV_OBJ_FLAG_HIDDEN);

    s_ctx->gesture_area = lv_obj_create(root);
    lv_obj_set_size(s_ctx->gesture_area, lv_pct(100), 48);
    lv_obj_set_pos(s_ctx->gesture_area, 0, 0);
    lv_obj_set_style_bg_opa(s_ctx->gesture_area, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_ctx->gesture_area, 0, 0);
    lv_obj_set_style_radius(s_ctx->gesture_area, 0, 0);
    lv_obj_clear_flag(s_ctx->gesture_area, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ctx->gesture_area, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ctx->gesture_area, gesture_event_cb, LV_EVENT_ALL, NULL);

    s_ctx->current_state = 0;
}

static void on_show(lv_obj_t *root, void *user_data)
{
    (void)root;
    (void)user_data;
    // stop_dot_anims();
    // start_idle_dots();
}

static void on_hide(lv_obj_t *root, void *user_data)
{
    (void)root;
    (void)user_data;
    // stop_dot_anims();
    stop_chat_scroll();
}

static void on_destroy(lv_obj_t *root, void *user_data)
{
    (void)root;
    (void)user_data;
    if (s_ctx) { free(s_ctx); s_ctx = NULL; }
}

static void on_event(lv_obj_t *root, int event_id, const void *data,
                     size_t data_len, void *user_data)
{
    (void)root;
    (void)user_data;

    if (!s_ctx) return;

    switch (event_id) {
    case APP_EVT_CHAT_MESSAGE:
        if (data && data_len >= sizeof(app_chat_msg_t)) {
            const app_chat_msg_t *msg = (const app_chat_msg_t *)data;
            lv_label_set_text(s_ctx->chat_label, msg->text);
            start_chat_scroll();
        }
        break;

    case APP_EVT_EMOTION_CHANGE:
        if (data && data_len >= sizeof(app_emotion_event_t)) {
            const app_emotion_event_t *evt = (const app_emotion_event_t *)data;
            bool found = false;
            for (int i = 0; i < (int)EMOTION_MAP_SIZE; i++) {
                if (strcmp(evt->emotion, s_emotion_map[i].name) == 0) {
                    lv_vpg_set_src(s_ctx->emoji_vpg, s_emotion_map[i].vpg);
                    found = true;
                    break;
                }
            }
            if (!found) {
                lv_vpg_set_src(s_ctx->emoji_vpg, &vpg_lxh_neutral);
            }
        }
        break;

    case APP_EVT_DEVICE_STATE:
        if (data && data_len >= sizeof(app_state_event_t)) {
            const app_state_event_t *se = (const app_state_event_t *)data;
            s_ctx->current_state = se->state;
            switch (se->state) {
            case 4:
                // start_idle_dots();
                lv_label_set_text(s_ctx->status_text_label, "待命");
                break;
            case 5:
                // start_connecting_dots();
                lv_label_set_text(s_ctx->status_text_label, "连接中...");
                break;
            case 6:
                // start_listening_dots();
                lv_label_set_text(s_ctx->status_text_label, "聆听中...");
                break;
            case 7:
                // start_speaking_dots();
                lv_label_set_text(s_ctx->status_text_label, "说话中...");
                                  lv_label_set_text(s_ctx->status_text_label, "正在回复...");
                break;
            default:
                // start_idle_dots();
                break;
            }
        }
        break;

    case APP_EVT_STATUS_TEXT:
        if (data && data_len >= sizeof(app_status_event_t)) {
            const app_status_event_t *st = (const app_status_event_t *)data;
            lv_label_set_text(s_ctx->status_text_label, st->text);
        }
        break;

    case APP_EVT_MUSIC_PROGRESS:
        break;

    case APP_EVT_MUSIC_HIDE:
        break;

    case APP_EVT_NETWORK_CHANGE:
        if (data && data_len >= sizeof(app_network_event_t)) {
            const app_network_event_t *ne = (const app_network_event_t *)data;
            lv_obj_set_style_text_color(s_ctx->status_net_label,
                              ne->connected ? lv_color_hex(0xCCCCCC) : lv_color_hex(0x555555), 0);
        }
        break;

    default:
        break;
    }
}

const pm_page_cbs_t page_chat_vpg_cbs = {
    .on_create = on_create,
    .on_show   = on_show,
    .on_hide   = on_hide,
    .on_destroy = on_destroy,
    .on_event  = on_event,
};
