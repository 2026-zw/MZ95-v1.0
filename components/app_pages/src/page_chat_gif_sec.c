#include "page_chat_gif_sec.h"
#include "app_pages.h"
#include "lv_vpg.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(CONFIG_MZ73_DUAL_LCD_DIFF_EMOJI) || defined(CONFIG_MZ73_DUAL_LCD_LR_EMOJI)

/* ── Extern declarations per secondary emoji set ────────── */

#if defined(CONFIG_MZ73_DUAL_LCD_DIFF_EMOJI)
/* LXH emoji set for secondary display */
extern const lv_image_dsc_t vpg_lxh_angry;
extern const lv_image_dsc_t vpg_lxh_happy;
extern const lv_image_dsc_t vpg_lxh_neutral;
extern const lv_image_dsc_t vpg_lxh_sad;
extern const lv_image_dsc_t vpg_lxh_think;
#define SEC_DEFAULT_EMOJI &vpg_lxh_neutral

#elif defined(CONFIG_MZ73_DUAL_LCD_LR_EMOJI)
/* ZW2-Right emoji set for secondary display */
extern const lv_image_dsc_t vpg_zw2r_happy;
extern const lv_image_dsc_t vpg_zw2r_sad;
extern const lv_image_dsc_t vpg_zw2r_thinking;
extern const lv_image_dsc_t vpg_zw2r_winking;
extern const lv_image_dsc_t vpg_zw2r_lighting;
extern const lv_image_dsc_t vpg_zw2r_listening;
#define SEC_DEFAULT_EMOJI &vpg_zw2r_winking
#endif

typedef struct {
    lv_obj_t *emoji_vpg;
    int current_state;
} chat_vpg_sec_ctx_t;

typedef struct {
    const char *name;
    const lv_image_dsc_t *vpg;
} emotion_map_t;

/* ── Emotion maps per secondary emoji set ───────────────── */

#if defined(CONFIG_MZ73_DUAL_LCD_DIFF_EMOJI)
/* 5 base emotions: angry, happy, neutral, sad, think */
static const emotion_map_t s_sec_emotion_map[] = {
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

#elif defined(CONFIG_MZ73_DUAL_LCD_LR_EMOJI)
/* 4 base emotions: happy, sad, thinking, winking (right version) */
static const emotion_map_t s_sec_emotion_map[] = {
    {"neutral",    &vpg_zw2r_winking},
    {"idle",       &vpg_zw2r_winking},
    {"happy",      &vpg_zw2r_happy},
    {"laughing",   &vpg_zw2r_happy},
    {"sad",        &vpg_zw2r_sad},
    {"angry",      &vpg_zw2r_sad},
    {"crying",     &vpg_zw2r_sad},
    {"loving",     &vpg_zw2r_happy},
    {"surprised",  &vpg_zw2r_happy},
    {"shocked",    &vpg_zw2r_happy},
    {"thinking",   &vpg_zw2r_thinking},
    {"cool",       &vpg_zw2r_winking},
    {"sleepy",     &vpg_zw2r_winking},
    {"winking",    &vpg_zw2r_winking},
    {"confused",   &vpg_zw2r_thinking},
    {"funny",      &vpg_zw2r_happy},
    {"embarrassed",&vpg_zw2r_winking},
    {"relaxed",    &vpg_zw2r_winking},
    {"delicious",  &vpg_zw2r_happy},
    {"kissy",      &vpg_zw2r_happy},
    {"confident",  &vpg_zw2r_winking},
    {"silly",      &vpg_zw2r_happy},
    {"excited",    &vpg_zw2r_happy},
    {"bored",      &vpg_zw2r_thinking},
    {"tired",      &vpg_zw2r_thinking},
    {"nervous",    &vpg_zw2r_thinking},
    {"worried",    &vpg_zw2r_thinking},
    {"proud",      &vpg_zw2r_happy},
    {"disgusted",  &vpg_zw2r_sad},
    {"frustrated", &vpg_zw2r_sad},
    {"annoyed",    &vpg_zw2r_sad},
    {"lighting",   &vpg_zw2r_lighting},
    {"listening",  &vpg_zw2r_listening},
};
#endif

#define SEC_EMOTION_MAP_SIZE (sizeof(s_sec_emotion_map) / sizeof(s_sec_emotion_map[0]))

static chat_vpg_sec_ctx_t *s_sec_ctx = NULL;

static void on_create(lv_obj_t *root, void *user_data)
{
    (void)user_data;

    s_sec_ctx = (chat_vpg_sec_ctx_t *)calloc(1, sizeof(chat_vpg_sec_ctx_t));

    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);

    s_sec_ctx->emoji_vpg = lv_vpg_create(root);
    lv_vpg_set_src(s_sec_ctx->emoji_vpg, SEC_DEFAULT_EMOJI);
    lv_obj_set_size(s_sec_ctx->emoji_vpg, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(s_sec_ctx->emoji_vpg, 0, 0);
    lv_obj_clear_flag(s_sec_ctx->emoji_vpg, LV_OBJ_FLAG_SCROLLABLE);

    s_sec_ctx->current_state = 0;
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
    if (s_sec_ctx) { free(s_sec_ctx); s_sec_ctx = NULL; }
}

static void on_event(lv_obj_t *root, int event_id, const void *data,
                     size_t data_len, void *user_data)
{
    (void)root;
    (void)user_data;

    if (!s_sec_ctx) return;

    switch (event_id) {
    case APP_EVT_EMOTION_CHANGE:
        if (data && data_len >= sizeof(app_emotion_event_t)) {
            const app_emotion_event_t *evt = (const app_emotion_event_t *)data;
            bool found = false;
            for (int i = 0; i < (int)SEC_EMOTION_MAP_SIZE; i++) {
                if (strcmp(evt->emotion, s_sec_emotion_map[i].name) == 0) {
                    /* lighting 只播放一次 */
                    bool is_one_shot = (strcmp(evt->emotion, "lighting") == 0);
                    lv_vpg_set_one_shot(s_sec_ctx->emoji_vpg, is_one_shot);
                    lv_vpg_set_src(s_sec_ctx->emoji_vpg, s_sec_emotion_map[i].vpg);
                    found = true;
                    break;
                }
            }
            if (!found) {
                lv_vpg_set_one_shot(s_sec_ctx->emoji_vpg, false);
                lv_vpg_set_src(s_sec_ctx->emoji_vpg, SEC_DEFAULT_EMOJI);
            }
        }
        break;

    case APP_EVT_DEVICE_STATE:
        if (data && data_len >= sizeof(app_state_event_t)) {
            const app_state_event_t *se = (const app_state_event_t *)data;
            s_sec_ctx->current_state = se->state;
        }
        break;

    default:
        break;
    }
}

const pm_page_cbs_t page_chat_gif_sec_cbs = {
    .on_create = on_create,
    .on_show   = on_show,
    .on_hide   = on_hide,
    .on_destroy = on_destroy,
    .on_event  = on_event,
};

#else /* !DIFF_EMOJI && !LR_EMOJI */

/* Stub: secondary page not available without diff emoji mode */
const pm_page_cbs_t page_chat_gif_sec_cbs = {
    .on_create = NULL,
    .on_show   = NULL,
    .on_hide   = NULL,
    .on_destroy = NULL,
    .on_event  = NULL,
};

#endif /* CONFIG_MZ73_DUAL_LCD_DIFF_EMOJI || CONFIG_MZ73_DUAL_LCD_LR_EMOJI */
