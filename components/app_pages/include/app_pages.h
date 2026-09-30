#ifndef APP_PAGES_H
#define APP_PAGES_H

#ifdef __cplusplus
extern "C" {
#endif

#include "page_manager.h"
#include "lvgl.h"
#include <stdbool.h>

/* ── Events ──────────────────────────────────────────────── */

#define APP_EVT_TIME_UPDATE       1
#define APP_EVT_WEATHER_UPDATE    2
#define APP_EVT_LUNAR_UPDATE      3

#define APP_EVT_CHAT_MESSAGE      10
#define APP_EVT_EMOTION_CHANGE    11
#define APP_EVT_DEVICE_STATE      12
#define APP_EVT_STATUS_TEXT       13

#define APP_EVT_MUSIC_PROGRESS    20
#define APP_EVT_MUSIC_HIDE        21
#define APP_EVT_NETWORK_CHANGE    22
#define APP_EVT_BATTERY_CHANGE    23
#define APP_EVT_WIFI_CONFIG_SSID  24

#define APP_EVT_VPG_DOWNLOAD_PROGRESS  30
#define APP_EVT_VPG_DOWNLOAD_DONE      31
#define APP_EVT_BLE_STATUS             32
#define APP_EVT_MUSIC_TITLE            33
#define APP_EVT_MUSIC_LYRIC            34
#define APP_EVT_MUSIC_PLAY_STATE       35

/* ── Result IDs (page → external via pm_send_action) ── */

#define APP_ACTION_CHAT_TOGGLE          1
#define APP_ACTION_LOCK_SCREEN_STYLE    2
#define APP_ACTION_MUSIC_TOGGLE         3
#define APP_ACTION_MUSIC_STOP           4
#define APP_ACTION_MUSIC_EXIT           5
#define APP_ACTION_MUSIC_NEXT           6
#define APP_ACTION_MUSIC_PREV           7
#define APP_ACTION_INIT_BLE_VPG      100

/* ── Lock screen styles ── */

#define APP_LOCK_STYLE_WEATHER  0
#define APP_LOCK_STYLE_VPG      1

/* ── Event data structs ── */

typedef struct { char time[16]; char date[43]; char weekday[16]; } app_time_event_t;
typedef struct { char weather[32]; char temp[16]; char city[32]; } app_weather_event_t;
typedef struct { char lunar_date[32]; } app_lunar_event_t;
typedef struct { char role[16]; char text[224]; } app_chat_msg_t;
typedef struct { char emotion[32]; } app_emotion_event_t;
typedef struct { int state; } app_state_event_t;
typedef struct { char text[128]; } app_status_event_t;
typedef struct { int current; int total; } app_music_progress_t;
typedef struct { bool connected; int rssi; } app_network_event_t;
typedef struct { int percent; bool charging; } app_battery_event_t;
typedef struct { char ssid[64]; } app_wifi_config_event_t;
typedef struct { uint8_t percent; uint8_t stage; } app_vpg_dl_progress_t;
typedef struct { bool downloading; bool success; int error_code; } app_vpg_dl_done_t;
typedef struct { bool connected; bool advertising; } app_ble_status_t;
typedef struct { bool playing; } app_music_state_t;

typedef struct {
    char time[16];
    char date[43];
    char weekday[16];
    char weather[32];
    char temp[16];
    char city[32];
    char lunar_date[32];
} app_display_state_t;

void app_cache_time(const app_time_event_t *te);
void app_cache_weather(const app_weather_event_t *we);
void app_cache_lunar(const app_lunar_event_t *le);
const app_display_state_t *app_get_display_state(void);

void app_ble_status_update(bool connected, bool advertising);
void app_vpg_dl_progress(uint8_t percent, uint8_t stage);
void app_vpg_dl_done(const char *path, bool success, int error_code);
void app_init_ble_vpg(void);

/* ── Page registry (add new pages to APP_PAGE_LIST, one line each) ── */

/*
#define APP_PAGE_LIST \
    X(LOCK_SCREEN, "LockScreen", page_lock_screen_cbs, false) \
    X(CHAT,        "Chat",       page_chat_cbs,        false) \
    X(CHAT_VPG,    "ChatVpg",    page_chat_vpg_cbs,    false) \
    X(CHAT_GIF,    "ChatGif",    page_chat_gif_cbs,    false) \
    X(WIFI_CONFIG, "WifiConfig", page_wifi_config_cbs, false) \
    X(LOCK_SCREEN_SETTINGS, "LockScreenSettings", page_lock_screen_settings_cbs, false) \
    X(BLE_TRANSFER, "BleTransfer", page_ble_transfer_cbs, false) \
    X(MUSIC_PLAYER, "MusicPlayer", page_music_player_cbs, false)
*/

#define APP_PAGE_LIST \
    X(CHAT_GIF,    "ChatGif",    page_chat_gif_cbs,    false) \
    X(CHAT_GIF_SEC,"ChatGifSec", page_chat_gif_sec_cbs,false) \
    X(WIFI_CONFIG, "WifiConfig", page_wifi_config_cbs, false) \

typedef enum {
#define X(id, name, cbs, ad) APP_PAGE_##id,
    APP_PAGE_LIST
#undef X
    APP_PAGE_COUNT,
} app_page_id_t;

extern pm_t *app_pages_pm;
extern pm_page_t *app_pages[];
extern int app_lock_screen_style;

int  app_pages_register_all(pm_t *pm);
pm_page_t *app_page(app_page_id_t id);

void app_navigate_to(app_page_id_t id);
void app_navigate_to_data(app_page_id_t id, const void *data, size_t len);
bool app_navigate_back(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_PAGES_H */
