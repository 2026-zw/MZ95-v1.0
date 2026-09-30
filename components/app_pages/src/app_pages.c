#include "app_pages.h"
#include <stdio.h>

void app_init_ble_vpg() {
    if (app_pages_pm) {
        pm_send_action(app_pages_pm, APP_ACTION_INIT_BLE_VPG, NULL, 0);
    }
}

#define X(id, name, cbs, ad) extern const pm_page_cbs_t cbs;
    APP_PAGE_LIST
#undef X

pm_t *app_pages_pm;
pm_page_t *app_pages[APP_PAGE_COUNT];
int app_lock_screen_style = APP_LOCK_STYLE_WEATHER;

int app_pages_register_all(pm_t *pm) {
    if (!pm) return -1;
    app_pages_pm = pm;

    static const struct {
        const char *name;
        const pm_page_cbs_t *cbs;
        bool keep_alive;
    } table[] = {
#define X(id, name, cbs, ad) {name, &cbs, ad},
        APP_PAGE_LIST
#undef X
    };

    for (int i = 0; i < APP_PAGE_COUNT; i++) {
        app_pages[i] = pm_register_page(pm, table[i].name, table[i].cbs, NULL);
        if (!app_pages[i]) return -1;
        pm_page_set_keep_alive(app_pages[i], table[i].keep_alive);
    }
    return 0;
}

pm_page_t *app_page(app_page_id_t id) {
    if (id < 0 || id >= APP_PAGE_COUNT) return NULL;
    return app_pages[id];
}

void app_navigate_to(app_page_id_t id) {
    pm_page_t *p = app_page(id);
    if (p) pm_push(app_pages_pm, p);
}

void app_navigate_to_data(app_page_id_t id, const void *data, size_t len) {
    pm_page_t *p = app_page(id);
    if (p) pm_push_with_data(app_pages_pm, p, data, len);
}

bool app_navigate_back(void) {
    return pm_pop(app_pages_pm);
}

static app_display_state_t s_display_state;

void app_cache_time(const app_time_event_t *te) {
    if (!te) return;
    snprintf(s_display_state.time, sizeof(s_display_state.time), "%s", te->time);
    snprintf(s_display_state.date, sizeof(s_display_state.date), "%s", te->date);
    snprintf(s_display_state.weekday, sizeof(s_display_state.weekday), "%s", te->weekday);
}

void app_cache_weather(const app_weather_event_t *we) {
    if (!we) return;
    snprintf(s_display_state.weather, sizeof(s_display_state.weather), "%s", we->weather);
    snprintf(s_display_state.temp, sizeof(s_display_state.temp), "%s", we->temp);
    snprintf(s_display_state.city, sizeof(s_display_state.city), "%s", we->city);
}

void app_cache_lunar(const app_lunar_event_t *le) {
    if (!le) return;
    snprintf(s_display_state.lunar_date, sizeof(s_display_state.lunar_date), "%s", le->lunar_date);
}

const app_display_state_t *app_get_display_state(void) {
    return &s_display_state;
}

void app_ble_status_update(bool connected, bool advertising) {
    if (!app_pages_pm) return;

    app_ble_status_t st = {
        .connected = connected,
        .advertising = advertising,
    };
    pm_broadcast_event(app_pages_pm, APP_EVT_BLE_STATUS, &st, sizeof(st));
}

void app_vpg_dl_progress(uint8_t percent, uint8_t stage) {
    if (!app_pages_pm) return;

    app_vpg_dl_progress_t pr = {
        .percent = percent,
        .stage = stage,
    };
    pm_broadcast_event(app_pages_pm, APP_EVT_VPG_DOWNLOAD_PROGRESS, &pr, sizeof(pr));
}

void app_vpg_dl_done(const char *path, bool success, int error_code) {
    if (!app_pages_pm) return;

    app_vpg_dl_done_t dn = {
        .downloading = false,
        .success = success,
        .error_code = error_code,
    };
    pm_broadcast_event(app_pages_pm, APP_EVT_VPG_DOWNLOAD_DONE, &dn, sizeof(dn));

    (void)path;
}