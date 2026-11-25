// time_manager.cc
#include "time_manager.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <esp_log.h>
#include <unistd.h>

#define TAG "TimeManager"

TimeManager::TimeManager() {
  // 初始化时间结构体
  memset(&tv_, 0, sizeof(tv_));
}

TimeManager::~TimeManager() {
  // 析构函数
}

bool TimeManager::GetSystemTime(struct timeval &tv) {
  int result = gettimeofday(&tv, NULL);
  if (result == 0) {
    tv_ = tv; // 保存到内部变量
    return true;
  }
  ESP_LOGE(TAG, "Failed to get system time");
  return false;
}

std::string TimeManager::GetSystemTimeZone() {
  // 方法1: 通过环境变量获取时区
  char *tz_env = getenv("TZ");
  if (tz_env) {
    tz_str_ = std::string(tz_env);
    return tz_str_;
  }

  // 方法2: 通过计算本地时间与UTC时间差获取时区
  time_t now = time(nullptr);
  struct tm local_tm, utc_tm;

  localtime_r(&now, &local_tm);
  gmtime_r(&now, &utc_tm);

  // 计算时区偏移(秒)
  double offset_seconds = difftime(mktime(&local_tm), mktime(&utc_tm));
  int offset_hours = (int)(offset_seconds / 3600);

  // 格式化为UTC±HH格式
  char tz_buffer[32];
  if (offset_hours >= 0) {
    snprintf(tz_buffer, sizeof(tz_buffer), "UTC-%d",
             offset_hours); // posix +-刚好相反
  } else {
    snprintf(tz_buffer, sizeof(tz_buffer), "UTC+%d", abs(offset_hours));
  }
  tz_str_ = std::string(tz_buffer);

  return tz_str_;
}

void TimeManager::SaveTimeSettings() {
  // 获取当前系统时间和时区
  GetSystemTime(tv_);
  GetSystemTimeZone();

  // 保存时间和时区设置
  auto time_settings = Settings("time", true);
  time_settings.SetInt("tv_sec", (uint32_t)tv_.tv_sec);
  time_settings.SetInt("tv_usec", (uint32_t)tv_.tv_usec);
  time_settings.SetString("tz_str", tz_str_);

  ESP_LOGI(TAG, "Saved system time: %d.%d, timezone: %s", (uint32_t)tv_.tv_sec,
           (uint32_t)tv_.tv_usec, tz_str_.c_str());
}

bool TimeManager::LoadTimeSettings() {
  auto time_settings = Settings("time", false);

  uint32_t saved_sec = time_settings.GetInt("tv_sec", 0);
  uint32_t saved_usec = time_settings.GetInt("tv_usec", 0);
  tz_str_ = time_settings.GetString("tz_str", "UTC-0");

  // 设置系统时间
  struct timeval saved_tv = {(time_t)saved_sec, (suseconds_t)saved_usec};
  if (SetSystemTimeZone(tz_str_) && SetSystemTime(saved_tv)) {
    ESP_LOGI(TAG, "Loaded system time: %d.%d, timezone: %s", saved_sec,
             saved_usec, tz_str_.c_str());
    return true;
  }

  return true;
}

bool TimeManager::SetSystemTime(const struct timeval &tv) {
  int result = settimeofday(&tv, NULL);
  if (result == 0) {
    tv_ = tv;
    return true;
  }
  ESP_LOGE(TAG, "Failed to set system time");
  return false;
}

bool TimeManager::SetSystemTimeZone(const std::string &tz_str) {
  // 设置环境变量
  if (setenv("TZ", tz_str.c_str(), 1) == 0) {
    tzset(); // 使时区生效
    tz_str_ = tz_str;
    return true;
  }
  ESP_LOGE(TAG, "Failed to set timezone");
  return false;
}

bool TimeManager::SetSystemTimeZone(int offset_hours) {
  // 设置环境变量
  char tz_buffer[32];
  if (offset_hours >= 0) {
    snprintf(tz_buffer, sizeof(tz_buffer), "UTC-%d",
             offset_hours); // posix +-刚好相反
  } else {
    snprintf(tz_buffer, sizeof(tz_buffer), "UTC+%d", abs(offset_hours));
  }
  auto tz_str = std::string(tz_buffer);
  if (setenv("TZ", tz_str.c_str(), 1) == 0) {
    tzset(); // 使时区生效
    tz_str_ = tz_str;
    return true;
  }
  ESP_LOGE(TAG, "Failed to set timezone");
  return false;
}

std::string TimeManager::GetTimeString() {
  GetSystemTime(tv_);
  char buffer[64];
  struct tm timeinfo;
  localtime_r(&tv_.tv_sec, &timeinfo);
  strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeinfo);
  return std::string(buffer);
}

std::string TimeManager::GetTimeZoneString() {
  GetSystemTimeZone();
  return tz_str_;
}