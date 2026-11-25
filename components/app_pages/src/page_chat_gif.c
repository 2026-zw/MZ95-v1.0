#include "page_chat_gif.h"
#include "app_pages.h"
#include "lv_vpg.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ── Extern declarations per emoji set ──────────────────── */

#if defined(CONFIG_EMOJI_SET_240)
extern const lv_image_dsc_t vpg_240_angry;
extern const lv_image_dsc_t vpg_240_confused;
extern const lv_image_dsc_t vpg_240_happy;
extern const lv_image_dsc_t vpg_240_idle;
extern const lv_image_dsc_t vpg_240_sad;
#define DEFAULT_EMOJI &vpg_240_idle

#elif defined(CONFIG_EMOJI_SET_160_LXH)
extern const lv_image_dsc_t vpg_lxh_angry;
extern const lv_image_dsc_t vpg_lxh_happy;
extern const lv_image_dsc_t vpg_lxh_neutral;
extern const lv_image_dsc_t vpg_lxh_sad;
extern const lv_image_dsc_t vpg_lxh_think;
#define DEFAULT_EMOJI &vpg_lxh_neutral

#elif defined(CONFIG_EMOJI_SET_160_ZW2)
  #ifdef CONFIG_MZ73_DUAL_LCD_LR_EMOJI
  extern const lv_image_dsc_t vpg_zw2l_happy;
  extern const lv_image_dsc_t vpg_zw2l_sad;
  extern const lv_image_dsc_t vpg_zw2l_thinking;
  extern const lv_image_dsc_t vpg_zw2l_winking;
  extern const lv_image_dsc_t vpg_zw2l_lighting;
  extern const lv_image_dsc_t vpg_zw2l_listening;
  #define DEFAULT_EMOJI &vpg_zw2l_winking
  #else
  extern const lv_image_dsc_t vpg_zw2_happy;
  extern const lv_image_dsc_t vpg_zw2_sad;
  extern const lv_image_dsc_t vpg_zw2_thinking;
  extern const lv_image_dsc_t vpg_zw2_winking;
  #define DEFAULT_EMOJI &vpg_zw2_winking
  #endif

#elif defined(CONFIG_EMOJI_SET_160_EMO2)
extern const lv_image_dsc_t vpg_emo2_angry;
extern const lv_image_dsc_t vpg_emo2_listening;
extern const lv_image_dsc_t vpg_emo2_loving;
extern const lv_image_dsc_t vpg_emo2_neutral;
extern const lv_image_dsc_t vpg_emo2_sad;
extern const lv_image_dsc_t vpg_emo2_thinking;
#define DEFAULT_EMOJI &vpg_emo2_neutral

#else
#error "No emoji set selected. Enable one in menuconfig: Xiaozhi Assistant → MZ73-S3-SM LCD Configuration → Emoji Set"
#endif

typedef struct {
    lv_obj_t *emoji_vpg;
    lv_obj_t *ota_progress_bar;
    lv_obj_t *ota_progress_label;
    int current_state;
} chat_vpg_ctx_t;

typedef struct {
    const char *name;
    const lv_image_dsc_t *vpg;
} emotion_map_t;

/* ── Emotion maps per emoji set ────────────────────────── */

#if defined(CONFIG_EMOJI_SET_240)
static const emotion_map_t s_emotion_map[] = {
    {"neutral",    &vpg_240_idle},
    {"idle",       &vpg_240_idle},
    {"happy",      &vpg_240_happy},
    {"laughing",   &vpg_240_happy},
    {"sad",        &vpg_240_sad},
    {"angry",      &vpg_240_angry},
    {"crying",     &vpg_240_sad},
    {"loving",     &vpg_240_happy},
    {"surprised",  &vpg_240_confused},
    {"shocked",    &vpg_240_confused},
    {"thinking",   &vpg_240_confused},
    {"cool",       &vpg_240_happy},
    {"sleepy",     &vpg_240_idle},
    {"winking",    &vpg_240_happy},
    {"confused",   &vpg_240_confused},
    {"funny",      &vpg_240_happy},
    {"embarrassed",&vpg_240_sad},
    {"relaxed",    &vpg_240_idle},
    {"delicious",  &vpg_240_happy},
    {"kissy",      &vpg_240_happy},
    {"confident",  &vpg_240_happy},
    {"silly",      &vpg_240_happy},
    {"excited",    &vpg_240_happy},
    {"bored",      &vpg_240_idle},
    {"tired",      &vpg_240_idle},
    {"nervous",    &vpg_240_confused},
    {"worried",    &vpg_240_confused},
    {"proud",      &vpg_240_happy},
    {"disgusted",  &vpg_240_angry},
    {"frustrated", &vpg_240_angry},
    {"annoyed",    &vpg_240_angry},
};

#elif defined(CONFIG_EMOJI_SET_160_LXH)
static const emotion_map_t s_emotion_map[] = {
    {"neutral",    &vpg_lxh_neutral},
    {"idle",       &vpg_lxh_neutral},
    {"happy",      &vpg_lxh_happy},
    {"laughing",   &vpg_lxh_happy},
    {"sad",        &vpg_lxh_sad},
    {"angry",      &vpg_lxh_angry},
    {"crying",     &vpg_lxh_sad},
    {"loving",     &vpg_lxh_happy},
    {"surprised",  &vpg_lxh_angry},
    {"shocked",    &vpg_lxh_angry},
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
    {"excited",    &vpg_lxh_happy},
    {"bored",      &vpg_lxh_neutral},
    {"tired",      &vpg_lxh_neutral},
    {"nervous",    &vpg_lxh_think},
    {"worried",    &vpg_lxh_think},
    {"proud",      &vpg_lxh_happy},
    {"disgusted",  &vpg_lxh_angry},
    {"frustrated", &vpg_lxh_angry},
    {"annoyed",    &vpg_lxh_angry},
};

#elif defined(CONFIG_EMOJI_SET_160_ZW2)
  #ifdef CONFIG_MZ73_DUAL_LCD_LR_EMOJI
  /* LR mode: primary screen uses ZW2-Left */
  static const emotion_map_t s_emotion_map[] = {
      {"neutral",    &vpg_zw2l_winking},
      {"idle",       &vpg_zw2l_winking},
      {"happy",      &vpg_zw2l_happy},
      {"laughing",   &vpg_zw2l_happy},
      {"sad",        &vpg_zw2l_sad},
      {"angry",      &vpg_zw2l_sad},
      {"crying",     &vpg_zw2l_sad},
      {"loving",     &vpg_zw2l_happy},
      {"surprised",  &vpg_zw2l_happy},
      {"shocked",    &vpg_zw2l_happy},
      {"thinking",   &vpg_zw2l_thinking},
      {"cool",       &vpg_zw2l_winking},
      {"sleepy",     &vpg_zw2l_winking},
      {"winking",    &vpg_zw2l_winking},
      {"confused",   &vpg_zw2l_thinking},
      {"funny",      &vpg_zw2l_happy},
      {"embarrassed",&vpg_zw2l_winking},
      {"relaxed",    &vpg_zw2l_winking},
      {"delicious",  &vpg_zw2l_happy},
      {"kissy",      &vpg_zw2l_happy},
      {"confident",  &vpg_zw2l_winking},
      {"silly",      &vpg_zw2l_happy},
      {"excited",    &vpg_zw2l_happy},
      {"bored",      &vpg_zw2l_thinking},
      {"tired",      &vpg_zw2l_thinking},
      {"nervous",    &vpg_zw2l_thinking},
      {"worried",    &vpg_zw2l_thinking},
      {"proud",      &vpg_zw2l_happy},
      {"disgusted",  &vpg_zw2l_sad},
      {"frustrated", &vpg_zw2l_sad},
      {"annoyed",    &vpg_zw2l_sad},
      {"lighting",   &vpg_zw2l_lighting},
      {"listening",  &vpg_zw2l_listening},
  };
  #else
  /* Normal ZW2 mode */
  static const emotion_map_t s_emotion_map[] = {
      {"neutral",    &vpg_zw2_winking},
      {"idle",       &vpg_zw2_winking},
      {"happy",      &vpg_zw2_happy},
      {"laughing",   &vpg_zw2_happy},
      {"sad",        &vpg_zw2_sad},
      {"angry",      &vpg_zw2_sad},
      {"crying",     &vpg_zw2_sad},
      {"loving",     &vpg_zw2_happy},
      {"surprised",  &vpg_zw2_happy},
      {"shocked",    &vpg_zw2_happy},
      {"thinking",   &vpg_zw2_thinking},
      {"cool",       &vpg_zw2_winking},
      {"sleepy",     &vpg_zw2_winking},
      {"winking",    &vpg_zw2_winking},
      {"confused",   &vpg_zw2_thinking},
      {"funny",      &vpg_zw2_happy},
      {"embarrassed",&vpg_zw2_winking},
      {"relaxed",    &vpg_zw2_winking},
      {"delicious",  &vpg_zw2_happy},
      {"kissy",      &vpg_zw2_happy},
      {"confident",  &vpg_zw2_winking},
      {"silly",      &vpg_zw2_happy},
      {"excited",    &vpg_zw2_happy},
      {"bored",      &vpg_zw2_thinking},
      {"tired",      &vpg_zw2_thinking},
      {"nervous",    &vpg_zw2_thinking},
      {"worried",    &vpg_zw2_thinking},
      {"proud",      &vpg_zw2_happy},
      {"disgusted",  &vpg_zw2_sad},
      {"frustrated", &vpg_zw2_sad},
      {"annoyed",    &vpg_zw2_sad},
  };
  #endif

#elif defined(CONFIG_EMOJI_SET_160_EMO2)
/* 6 base emotions: angry, listening, loving, neutral, sad, thinking */
static const emotion_map_t s_emotion_map[] = {
    {"neutral",    &vpg_emo2_neutral},
    {"idle",       &vpg_emo2_neutral},
    {"happy",      &vpg_emo2_loving},
    {"laughing",   &vpg_emo2_loving},
    {"sad",        &vpg_emo2_sad},
    {"angry",      &vpg_emo2_angry},
    {"crying",     &vpg_emo2_sad},
    {"loving",     &vpg_emo2_loving},
    {"surprised",  &vpg_emo2_thinking},
    {"shocked",    &vpg_emo2_thinking},
    {"thinking",   &vpg_emo2_thinking},
    {"cool",       &vpg_emo2_neutral},
    {"sleepy",     &vpg_emo2_neutral},
    {"winking",    &vpg_emo2_loving},
    {"confused",   &vpg_emo2_thinking},
    {"funny",      &vpg_emo2_loving},
    {"embarrassed",&vpg_emo2_neutral},
    {"relaxed",    &vpg_emo2_neutral},
    {"delicious",  &vpg_emo2_loving},
    {"kissy",      &vpg_emo2_loving},
    {"confident",  &vpg_emo2_neutral},
    {"silly",      &vpg_emo2_loving},
    {"excited",    &vpg_emo2_loving},
    {"bored",      &vpg_emo2_thinking},
    {"tired",      &vpg_emo2_thinking},
    {"nervous",    &vpg_emo2_thinking},
    {"worried",    &vpg_emo2_thinking},
    {"proud",      &vpg_emo2_loving},
    {"disgusted",  &vpg_emo2_angry},
    {"frustrated", &vpg_emo2_angry},
    {"annoyed",    &vpg_emo2_angry},
    {"listening",  &vpg_emo2_listening},
};
#endif

#define EMOTION_MAP_SIZE (sizeof(s_emotion_map) / sizeof(s_emotion_map[0]))

/* ── Per-instance context via lv_obj user_data ─────────── */

static chat_vpg_ctx_t *get_ctx(lv_obj_t *root) {
    return (chat_vpg_ctx_t *)lv_obj_get_user_data(root);
}

static void img_click_cb(lv_event_t *e) {
    (void)e;
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_CHAT_TOGGLE, NULL, 0);
    }
}

static void on_create(lv_obj_t *root, void *user_data)
{
    (void)user_data;

    chat_vpg_ctx_t *ctx = (chat_vpg_ctx_t *)calloc(1, sizeof(chat_vpg_ctx_t));
    lv_obj_set_user_data(root, ctx);

    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);

    ctx->emoji_vpg = lv_vpg_create(root);
    lv_vpg_set_src(ctx->emoji_vpg, DEFAULT_EMOJI);
    lv_obj_set_size(ctx->emoji_vpg, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(ctx->emoji_vpg, 0, 0);
    lv_obj_clear_flag(ctx->emoji_vpg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(ctx->emoji_vpg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ctx->emoji_vpg, img_click_cb, LV_EVENT_CLICKED, NULL);

    /* Keep OTA progress visible over the animated face. */
    ctx->ota_progress_label = lv_label_create(root);
    lv_label_set_text(ctx->ota_progress_label, "OTA 0%");
    lv_obj_set_style_text_color(ctx->ota_progress_label, lv_color_white(), 0);
    lv_obj_set_style_bg_color(ctx->ota_progress_label, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ctx->ota_progress_label, LV_OPA_70, 0);
    lv_obj_set_style_pad_hor(ctx->ota_progress_label, 6, 0);
    lv_obj_set_style_pad_ver(ctx->ota_progress_label, 2, 0);
    lv_obj_set_style_text_align(ctx->ota_progress_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ctx->ota_progress_label, LV_ALIGN_CENTER, 0, -14);
    lv_obj_add_flag(ctx->ota_progress_label, LV_OBJ_FLAG_HIDDEN);

    ctx->ota_progress_bar = lv_bar_create(root);
    lv_obj_set_size(ctx->ota_progress_bar, LV_PCT(82), 10);
    lv_bar_set_range(ctx->ota_progress_bar, 0, 100);
    lv_bar_set_value(ctx->ota_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_align(ctx->ota_progress_bar, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_style_bg_color(ctx->ota_progress_bar, lv_color_hex(0x333333), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ctx->ota_progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ctx->ota_progress_bar, lv_color_hex(0x35C7FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ctx->ota_progress_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_add_flag(ctx->ota_progress_bar, LV_OBJ_FLAG_HIDDEN);

    ctx->current_state = 0;
}

static void on_show(lv_obj_t *root, void *user_data)
{
    (void)root;
    (void)user_data;
}

static void on_hide(lv_obj_t *root, void *user_data)
{
    (void)root;
    (void)user_data;
}

static void on_destroy(lv_obj_t *root, void *user_data)
{
    (void)root;
    (void)user_data;
    chat_vpg_ctx_t *ctx = get_ctx(root);
    if (ctx) {
        free(ctx);
        lv_obj_set_user_data(root, NULL);
    }
}

static void on_event(lv_obj_t *root, int event_id, const void *data,
                     size_t data_len, void *user_data)
{
    (void)root;
    (void)user_data;

    chat_vpg_ctx_t *ctx = get_ctx(root);
    if (!ctx) return;

    switch (event_id) {
    case APP_EVT_CHAT_MESSAGE:
        if (data && data_len >= sizeof(app_chat_msg_t)) {
            const app_chat_msg_t *evt = (const app_chat_msg_t *)data;
            if (strcmp(evt->role, "ota") == 0) {
                if (strcmp(evt->text, "hide") == 0) {
                    lv_obj_add_flag(ctx->ota_progress_label, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(ctx->ota_progress_bar, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_clear_flag(ctx->emoji_vpg, LV_OBJ_FLAG_HIDDEN);
                    break;
                }
                int percent = 0;
                unsigned speed_kbps = 0;
                sscanf(evt->text, "%d %u", &percent, &speed_kbps);
                if (percent < 0) percent = 0;
                if (percent > 100) percent = 100;
                lv_label_set_text_fmt(ctx->ota_progress_label, "OTA %d%%  %uKB/s", percent, speed_kbps);
                lv_bar_set_value(ctx->ota_progress_bar, percent, LV_ANIM_OFF);
                lv_obj_add_flag(ctx->emoji_vpg, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(ctx->ota_progress_label, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(ctx->ota_progress_bar, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(ctx->ota_progress_label);
                lv_obj_move_foreground(ctx->ota_progress_bar);
            }
        }
        break;

    case APP_EVT_EMOTION_CHANGE:
        if (data && data_len >= sizeof(app_emotion_event_t)) {
            const app_emotion_event_t *evt = (const app_emotion_event_t *)data;
            bool found = false;
            for (int i = 0; i < (int)EMOTION_MAP_SIZE; i++) {
                if (strcmp(evt->emotion, s_emotion_map[i].name) == 0) {
                    /* lighting 只播放一次 */
                    bool is_one_shot = (strcmp(evt->emotion, "lighting") == 0);
                    lv_vpg_set_one_shot(ctx->emoji_vpg, is_one_shot);
                    lv_vpg_set_src(ctx->emoji_vpg, s_emotion_map[i].vpg);
                    found = true;
                    break;
                }
            }
            if (!found) {
                lv_vpg_set_one_shot(ctx->emoji_vpg, false);
                lv_vpg_set_src(ctx->emoji_vpg, DEFAULT_EMOJI);
            }
        }
        break;

    case APP_EVT_DEVICE_STATE:
        if (data && data_len >= sizeof(app_state_event_t)) {
            const app_state_event_t *se = (const app_state_event_t *)data;
            ctx->current_state = se->state;
        }
        break;

    case APP_EVT_STATUS_TEXT:
        break;

    case APP_EVT_NETWORK_CHANGE:
        break;

    default:
        break;
    }
}

const pm_page_cbs_t page_chat_gif_cbs = {
    .on_create = on_create,
    .on_show   = on_show,
    .on_hide   = on_hide,
    .on_destroy = on_destroy,
    .on_event  = on_event,
};
