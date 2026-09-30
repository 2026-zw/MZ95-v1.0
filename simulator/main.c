/**
 * @file main.c
 * PC Simulator entry point: SDL init, page manager, mock data
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "app_pages.h"
#include "app_toast.h"
#include "lv_conf.h"
#include "lvgl.h"
#include "page_manager.h"

static uint32_t custom_tick_get(void) {
  static uint64_t start_ms = 0;
  if (start_ms == 0) {
    struct timeval tv_start;
    gettimeofday(&tv_start, NULL);
    start_ms = (uint64_t)tv_start.tv_sec * 1000ULL +
               (uint64_t)tv_start.tv_usec / 1000ULL;
  }

  struct timeval tv_now;
  gettimeofday(&tv_now, NULL);
  uint64_t now_ms =
      (uint64_t)tv_now.tv_sec * 1000ULL + (uint64_t)tv_now.tv_usec / 1000ULL;
  return (uint32_t)(now_ms - start_ms);
}

static pm_t *g_pm = NULL;
static volatile int g_running = 1;

static const char *lunar_dates[] = {
    "正月初一", "二月十五", "三月二十", "四月初八", "五月端午",
    "六月十九", "七夕",     "八月十五", "九月初九", "腊月三十"};

static const char *weather_types[] = {"晴",   "多云", "阴",
                                      "小雨", "大雨", "小雪"};

static void post_time_event(void) {
  time_t now = time(NULL);
  struct tm *t = localtime(&now);

  app_time_event_t evt;
  strftime(evt.time, sizeof(evt.time), "%H:%M", t);
  snprintf(evt.date, sizeof(evt.date), "%d年%d月%d日", t->tm_year + 1900,
           t->tm_mon + 1, t->tm_mday);
  const char *wd[] = {"星期日", "星期一", "星期二", "星期三",
                      "星期四", "星期五", "星期六"};
  snprintf(evt.weekday, sizeof(evt.weekday), "%s", wd[t->tm_wday]);

  app_cache_time(&evt);
  pm_send_event(g_pm, APP_EVT_TIME_UPDATE, &evt, sizeof(evt));
}

static void post_weather_event(void) {
  app_weather_event_t evt;
  snprintf(evt.weather, sizeof(evt.weather), "%s", weather_types[rand() % 6]);
  snprintf(evt.temp, sizeof(evt.temp), "%d°C", 15 + (rand() % 20));
  snprintf(evt.city, sizeof(evt.city), "上海");
  app_cache_weather(&evt);
  pm_send_event(g_pm, APP_EVT_WEATHER_UPDATE, &evt, sizeof(evt));
}

static void post_lunar_event(void) {
  app_lunar_event_t evt;
  snprintf(evt.lunar_date, sizeof(evt.lunar_date), "%s",
           lunar_dates[rand() % 10]);
  app_cache_lunar(&evt);
  pm_send_event(g_pm, APP_EVT_LUNAR_UPDATE, &evt, sizeof(evt));
}

static void post_state_event(int state) {
  app_state_event_t evt = {.state = state};
  pm_send_event(g_pm, APP_EVT_DEVICE_STATE, &evt, sizeof(evt));
}

static void post_chat_msg(const char *role, const char *text) {
  app_chat_msg_t evt;
  snprintf(evt.role, sizeof(evt.role), "%s", role);
  snprintf(evt.text, sizeof(evt.text), "%s", text);
  pm_send_event(g_pm, APP_EVT_CHAT_MESSAGE, &evt, sizeof(evt));
}

static void post_emotion(const char *emotion) {
  app_emotion_event_t evt;
  snprintf(evt.emotion, sizeof(evt.emotion), "%s", emotion);
  pm_send_event(g_pm, APP_EVT_EMOTION_CHANGE, &evt, sizeof(evt));
}

static void async_push_chat(void *arg) {
  (void)arg;
  pm_push(g_pm, app_page(APP_PAGE_CHAT_VPG));
}

static void async_pop(void *arg) {
  (void)arg;
  pm_pop(g_pm);
}

static void async_push_wifi_config(void *arg) {
  (void)arg;
  pm_push(g_pm, app_page(APP_PAGE_WIFI_CONFIG));
}

static void async_push_music(void *arg) {
  (void)arg;
  pm_push(g_pm, app_page(APP_PAGE_MUSIC_PLAYER));
}

static void post_music_title(const char *title) {
  pm_send_event(g_pm, APP_EVT_MUSIC_TITLE, title, strlen(title) + 1);
}

static void post_music_lyric(const char *lyric) {
  pm_send_event(g_pm, APP_EVT_MUSIC_LYRIC, lyric, strlen(lyric) + 1);
}

static void post_music_progress(int current, int total) {
  app_music_progress_t evt = {.current = current, .total = total};
  pm_send_event(g_pm, APP_EVT_MUSIC_PROGRESS, &evt, sizeof(evt));
}

static void post_wifi_config_ssid(const char *ssid) {
  app_wifi_config_event_t evt;
  snprintf(evt.ssid, sizeof(evt.ssid), "%s", ssid);
  pm_send_event(g_pm, APP_EVT_WIFI_CONFIG_SSID, &evt, sizeof(evt));
}

static void wifi_config_cycle(void) {
  lv_async_call(async_push_wifi_config, NULL);
  usleep(500000);
  post_wifi_config_ssid("zuowei-DA69");
  usleep(20000000);

  lv_async_call(async_pop, NULL);
  usleep(2000000);
}

static void music_player_cycle(void) {
  lv_async_call(async_push_music, NULL);
  usleep(500000);

  post_music_title("晴天 - 周杰伦");
  post_music_lyric("故事的小黄花\n从出生那年就飘着\n童年的荡秋千\n随记忆一直晃到现在");
  post_music_progress(0, 269);
  usleep(2000000);

  for (int t = 10; t <= 269; t += 10) {
    post_music_progress(t, 269);
    if (t == 80) {
      post_music_lyric("刮风这天 我试过握着你手\n但偏偏 雨渐渐 大到我看你不见");
    }
    if (t == 160) {
      post_music_lyric("还要多久 我才能在你身边\n等到放晴的那天\n也许我会比较好一点");
    }
    usleep(300000);
  }

  post_music_lyric("从前从前 有个人爱你很久\n但偏偏 风渐渐 把距离吹得好远");
  usleep(3000000);

  lv_async_call(async_pop, NULL);
  usleep(2000000);
}

static void conversation_cycle(void) {
  lv_async_call(async_push_chat, NULL);
  usleep(200000);

  post_state_event(5);
  usleep(1000000);

  post_chat_msg("user", "今天天气怎么样？");
  usleep(1000000);

  post_state_event(6);
  usleep(1000000);

  post_chat_msg("assistant", "今天上海晴天，气温28度");
  usleep(1000000);

  post_chat_msg("assistant",
                "1211244324214的发生的贡嘎山的个34的风格不是浮点数"
                "个任何个人和我说烦得很刚收到货打都是发生的发生电话个");
  usleep(1000000);

  post_emotion("happy");
  usleep(3000000);

  post_state_event(3);
  usleep(5000000);

  lv_async_call(async_pop, NULL);
  usleep(2000000);
}

static void *mock_data_thread(void *arg) {
  (void)arg;

  int tick = 0;

  while (g_running) {
    post_time_event();

    if (tick % 10 == 0) {
      post_weather_event();
      post_lunar_event();
    }

    if (tick % 30 == 5) {
      conversation_cycle();
    }

    if (tick == 3) {
      music_player_cycle();
    }

    // if (tick == 5) {
    //   wifi_config_cycle();
    // }

    tick++;
    usleep(1000000);
  }
  return NULL;
}

static void on_page_result(pm_page_t *page, int result_id, const void *data,
                            size_t data_len, void *user_data) {
  (void)page;
  (void)data;
  (void)data_len;
  (void)user_data;

  if (result_id == APP_ACTION_CHAT_TOGGLE) {
    PM_LOGI("Main", "Chat toggle result received!");
  } else if (result_id == APP_ACTION_MUSIC_EXIT) {
    PM_LOGI("Main", "Music exit");
  } else if (result_id == APP_ACTION_MUSIC_TOGGLE) {
    PM_LOGI("Main", "Music toggle play/pause");
  } else if (result_id == APP_ACTION_MUSIC_STOP) {
    PM_LOGI("Main", "Music stop");
  } else if (result_id == APP_ACTION_MUSIC_NEXT) {
    PM_LOGI("Main", "Music next track");
  } else if (result_id == APP_ACTION_MUSIC_PREV) {
    PM_LOGI("Main", "Music prev track");
  }
};

int main(void) {
  lv_init();

  lv_display_t *disp = lv_sdl_window_create(LV_DISPLAY_DEFAULT_HOR_RES,
                                            LV_DISPLAY_DEFAULT_VER_RES);

  lv_sdl_mouse_create();
  lv_sdl_keyboard_create();
  lv_sdl_mousewheel_create();

  lv_tick_set_cb(custom_tick_get);

  g_pm = pm_create(disp);
  pm_on_action(g_pm, on_page_result, NULL);

  app_pages_register_all(g_pm);
  app_toast_init();
  // app_toast_show("这是一个Toast提示", 2000);
  // app_toast_show_ex("这是第二条Toast提示!", 3000, 500, lv_color_hex(0x00FF00));
  // app_toast_show_ex("这是第三条Toast提示!", 4000, 500, lv_color_hex(0x0000FF));

  pm_push(g_pm, app_page(APP_PAGE_CHAT_VPG));

  pthread_t tid;
  pthread_create(&tid, NULL, mock_data_thread, NULL);

  while (1) {
    uint32_t time_till_next = lv_timer_handler();
    if (time_till_next > 1)
      time_till_next = 1;
    usleep(time_till_next * 1000);
  }

  g_running = 0;
  pthread_join(tid, NULL);
  return 0;
}
