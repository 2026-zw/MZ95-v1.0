#include "app_toast.h"
#include "app_fonts.h"
#include <stdlib.h>
#include <string.h>

#define TOAST_MAX_WIDTH    260
#define TOAST_PAD_H        20
#define TOAST_PAD_V        10
#define TOAST_BOTTOM_OFF   40
#define TOAST_DEFAULT_FADE 500
#define TOAST_MIN_DURATION 300
#define TOAST_COLOR_NONE {0}

typedef struct toast_item {
    char *text;
    uint32_t duration_ms;
    uint32_t fade_ms;
    lv_color_t color;
    bool has_color;
    struct toast_item *next;
} toast_item_t;

static toast_item_t *s_head = NULL;
static toast_item_t *s_tail = NULL;
static lv_obj_t *s_container = NULL;
static const lv_font_t *s_font = APP_FONT_TOAST;

static void enqueue(toast_item_t *item) {
    item->next = NULL;
    if (s_tail) {
        s_tail->next = item;
    } else {
        s_head = item;
    }
    s_tail = item;
}

static toast_item_t *dequeue(void) {
    toast_item_t *item = s_head;
    if (item) {
        s_head = item->next;
        if (!s_head) s_tail = NULL;
        item->next = NULL;
    }
    return item;
}

static void clear_queue(void) {
    while (s_head) {
        toast_item_t *item = dequeue();
        free(item->text);
        free(item);
    }
}

static void show_next(void);

static void opa_cb(void *var, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void anim_ready_cb(lv_anim_t *a) {
    (void)a;
    if (s_container) {
        lv_obj_del(s_container);
        s_container = NULL;
    }
    show_next();
}

static void show_next(void) {
    toast_item_t *item = dequeue();
    if (!item) return;

    lv_obj_t *parent = lv_layer_top();

    s_container = lv_obj_create(parent);
    lv_obj_remove_style_all(s_container);
    lv_obj_set_style_bg_opa(s_container, LV_OPA_80, 0);
    lv_obj_set_style_bg_color(s_container, lv_color_hex(0x222222), 0);
    lv_obj_set_style_radius(s_container, 20, 0);
    lv_obj_set_style_pad_hor(s_container, TOAST_PAD_H, 0);
    lv_obj_set_style_pad_ver(s_container, TOAST_PAD_V, 0);
    lv_obj_set_style_max_width(s_container, TOAST_MAX_WIDTH, 0);
    lv_obj_clear_flag(s_container,
                      LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_width(s_container, LV_SIZE_CONTENT);
    lv_obj_set_height(s_container, LV_SIZE_CONTENT);

    lv_obj_t *label = lv_label_create(s_container);
    lv_label_set_text(label, item->text);
    lv_obj_set_style_text_font(label, s_font, 0);
    lv_obj_set_style_text_color(label, item->has_color ? item->color
                                                       : lv_color_white(), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(label, LV_SIZE_CONTENT);
    lv_obj_set_height(label, LV_SIZE_CONTENT);

    lv_obj_align(s_container, LV_ALIGN_BOTTOM_MID, 0, -TOAST_BOTTOM_OFF);

    uint32_t fade = item->fade_ms > 0 ? item->fade_ms : TOAST_DEFAULT_FADE;

    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, s_container);
    lv_anim_set_exec_cb(&anim, opa_cb);
    lv_anim_set_values(&anim, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_time(&anim, fade);
    lv_anim_set_delay(&anim, item->duration_ms);
    lv_anim_set_ready_cb(&anim, anim_ready_cb);
    lv_anim_start(&anim);

    free(item->text);
    free(item);
}

void app_toast_init(void) {
    s_head = NULL;
    s_tail = NULL;
    s_container = NULL;
    s_font = APP_FONT_TOAST;
}

void app_toast_show(const char *text, uint32_t duration_ms) {
    app_toast_show_ex(text, duration_ms, TOAST_DEFAULT_FADE, lv_color_white());
}

void app_toast_show_ex(const char *text, uint32_t duration_ms,
                       uint32_t fade_ms, lv_color_t color) {
    if (!text || !text[0]) return;

    toast_item_t *item = (toast_item_t *)calloc(1, sizeof(toast_item_t));
    if (!item) return;

    item->text = strdup(text);
    item->duration_ms = duration_ms < TOAST_MIN_DURATION ? TOAST_MIN_DURATION
                                                         : duration_ms;
    item->fade_ms = fade_ms;
    item->color = color;
    item->has_color = true;

    enqueue(item);

    if (!s_container) {
        show_next();
    }
}

void app_toast_set_font(const lv_font_t *font) {
    if (font) s_font = font;
}

void app_toast_cancel_all(void) {
    clear_queue();
    if (s_container) {
        lv_anim_delete(s_container, opa_cb);
        lv_obj_del(s_container);
        s_container = NULL;
    }
}
