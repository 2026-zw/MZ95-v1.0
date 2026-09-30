#pragma once

#include "application.h"
#include "assets/lang_config.h"
#include "audio/codecs/vb6824_audio_codec.h"
#include "button.h"
#include "config.h"
#include "display.h"
#include "driver/gpio.h"
#include "driver/spi_common.h"

#include <driver/i2c_master.h>
#include <driver/spi_common.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_log.h>
#include <ssid_manager.h>
#include <wifi_configuration_ap.h>
#include <wifi_station.h>
// #include "esp_lcd_panel_st7789_fix.h"
#include "../../../_common_v2/mcp/mcp_alarm.hpp"
// #include "esp_lcd_panel_jd9853.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "hal/gpio_types.h"
#include "led/single_led.h"
#include "mcp_aec_controller.hpp"
#include "mcp_ota_checker.hpp"
#include "mcp_servo_controller.hpp"
#include "pm_board_display.hpp"
#include "settings.h"
#include "soc/gpio_num.h"
#include "wifi_board.h"
#include "dual_network_board.h"

#include <ssid_manager.h>
#include <wifi_configuration_ap.h>
#include <wifi_station.h>

// #ifdef CONFIG_USE_BLUFI_NET_CONFIGURING
// #include "doit_blufi.h"
// #include "doit_blufi_storage.h"
// #include "esp_mac.h"
// #endif

#define TAG "Mz01C3Lcd"

class Mz01C3Lcd : public DualNetworkBoard {
public:
  bool should_resume_bl_play_ = false;
  bool should_resume_bl_play_from_alarm_ = false;

private:
  Button *boot_button_ = nullptr;
  VbAduioCodec *audio_codec_ = nullptr;
  esp_timer_handle_t boot_sound_timer_ = nullptr;
  esp_timer_handle_t toast_timer_ = nullptr;
  Display *display_ = nullptr;
  Backlight *backlight_ = nullptr;

#ifdef CONFIG_MZ73_DUAL_LCD
  esp_lcd_panel_io_handle_t panel_io_2_ = nullptr;
  esp_lcd_panel_handle_t panel_2_ = nullptr;
#endif

  Settings *settings_7014_ = nullptr;
  std::string music_name = "";
  std::string music_lyric = "";
  uint32_t play_time = 0;
  uint32_t play_duration = 0;
  lv_obj_t *toast_cont = NULL;
  lv_obj_t *toast_label = NULL;
  bool is_alarm_ringing_ = false;

#if defined(CONFIG_USE_DEVICE_AEC)
  void ToggleRealtimeChatMode();
#endif

  void ForceIdle();
  void InitializeButtons();
  void InitializeSpi();
  void InitializeLcdDisplay();
  void InitializeBacklight();
  void InitializeServos();
  void InitializeMotors();

  static void ServoTaskFunc(void *arg);
  static QueueHandle_t servo_queue_;

  friend class McpServoController;

public:
  Mz01C3Lcd();

  void ToastOpen(uint32_t timeout_ms, const char *text);
  void ToastOpen(uint32_t timeout_ms, const char *text, lv_color_t text_color);
  void ToastForceClose();

  virtual AudioCodec *GetAudioCodec() override;
  virtual Display *GetDisplay() override;
  virtual Backlight *GetBacklight() override;
  virtual void OnStateChanged() override;
};
