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
#include "../../_common_v2/mcp/mcp_alarm.hpp"
#include "auto_shutdown_timer.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "hal/gpio_types.h"
#include "led/single_led.h"
#include "mcp_aec_controller.hpp"
#include "mcp_ota_checker.hpp"
#include "mz95_power_manager.h"
#include "sc7a20.h"
#include "settings.h"
#include "soc/gpio_num.h"
#include "wifi_board.h"
#include "dual_network_board.h"

#include <atomic>
#include <string_view>

class ChatSessionManager;
class BoardMcp;

class Mz95V1Board : public DualNetworkBoard {
public:
  bool should_resume_bl_play_ = false;
  bool should_resume_bl_play_from_alarm_ = false;

private:
  ChatSessionManager* chat_session_manager_ = nullptr;
  BoardMcp* board_mcp_ = nullptr;
  Button *boot_button_ = nullptr;
  // BOOT 键与整机电源键是同一个键：开机时按键往往仍被按住，这一次"按下"
  // 不是用户操作。置 true 后吞掉该次按键的所有事件（长按/连按），
  // 直到检测到下一次真正的按下（PRESS_DOWN）才恢复，否则开机长按会立刻关机。
  bool boot_button_swallow_press_ = false;
  VbAduioCodec *audio_codec_ = nullptr;
  esp_timer_handle_t toast_timer_ = nullptr;
  Display *display_ = nullptr;
  Backlight *backlight_ = nullptr;

  Settings *settings_7014_ = nullptr;
  std::string music_name = "";
  std::string music_lyric = "";
  uint32_t play_time = 0;
  uint32_t play_duration = 0;
  lv_obj_t *toast_cont = NULL;
  lv_obj_t *toast_label = NULL;
  bool is_alarm_ringing_ = false;

  // 无操作自动关机：idle / AP 配网 / 待激活 状态下无操作超时后整机断电。
  // 用静态指针是为了让无捕获的触摸回调也能调用 NotifyUserActivity()。
  static AutoShutdownTimer *auto_shutdown_timer_;

  // ---- 外部器件（I2C / ADC）----
  // G sensor：SC7A20（驱动 sc7a20.h / sc7a20.cc，同厂已跑通那套的一比一复刻）
  i2c_master_bus_handle_t i2c_bus_ = nullptr;
  Sc7a20 *sc7a20_ = nullptr;
  esp_timer_handle_t sc7a20_timer_ = nullptr;
  Mz95PowerManager *power_manager_ = nullptr;  // 电池电压 / 外部电源 / 低压保护

#if defined(CONFIG_USE_DEVICE_AEC)
  void ToggleRealtimeChatMode();
#endif

  void ForceIdle();
  void InitializeButtons();
  void InitializeSpi();
  void InitializeLcdDisplay();
  void InitializeBacklight();
  void InitializeMotors();
  void InitializeGSensor();
  void LogGSensor();
  void InitializePowerManager();
  void InitializeAutoShutdown();
  bool IsDcInPowered();
  const char *AutoShutdownBlockReason();
  // 播放关机提示音并等待完成，随后执行实际断电。
  // sound 允许低电量时用 low_battery.ogg 代替默认关机音；sound_wait_ms 为
  // 等待该提示音播完的最长时间（低电量语音通常比关机音长）。
  void PowerOff(bool automatic = false,
                const std::string_view &sound = Lang::Sounds::OGG_SHUTDOWN,
                int sound_wait_ms = 2000);
  // 执行 MCU_SLEEP 拉低和 deep sleep 兜底，避免重复进入关机流程。
  void CutPower();
  std::atomic<bool> power_off_started_{false};
  std::atomic<bool> automatic_power_off_{false};
  int power_off_sound_wait_ms_ = 2000;

  // 低电量保护：<=25% 进入「空电」状态，先播低电语音，再给 10 秒倒计时；
  // 期间插上充电线则取消，超时仍没充电则断电。
  static constexpr int kLowBatteryPercent = 25;
  static constexpr int kLowBatteryGraceSeconds = 10;
  // low_battery_shutdown.ogg 约 2.3 s，留足余量等它播完再断电。
  static constexpr int kLowBatterySoundWaitMs = 4000;
  // 电压兜底（过放保护）仍走原来的「告警 + 语音 + 断电」流程。
  void RequestLowBatteryShutdown(bool at_boot);
  void RunLowBatteryShutdown();
  // 低电倒计时流程（开机和运行中统一）。
  void BeginLowBatteryCountdown();
  void CancelLowBatteryCountdown(bool charger_connected);
  void ExpireLowBatteryCountdown();
  bool low_battery_countdown_active_ = false;
  int low_battery_grace_ticks_ = 0;
  int low_battery_ticks_ = 0;
  // 充电时常驻电池图标：只在跨档（25/50/75/100）时重绘。
  int last_charging_stage_ = -1;
  std::atomic<bool> low_battery_shutdown_started_{false};
  std::atomic<bool> low_battery_at_boot_{false};
  std::atomic<bool> audio_service_ready_{false};

  // ---- 低电量关机后「插充电线不自动开机」----
  // 电源 MCU(CA51M550S1A) 在插入 DC/USB 时会自己给整机上电，固件无法改 MCU，
  // 所以在 NVS 里记一个「上次是低电量自动关机」的标志：
  // 下次开机如果没检测到用户按电源键(BOOT/GPIO0)，说明是充电线自动上电的，
  // 立刻断电并保持关机，直到用户手动按电源键。
  void HandleLowBatteryPowerOnGuard();
  bool WaitForPowerKeyPress(int timeout_ms);
  void StayOffUntilPowerKey();

public:
  Mz95V1Board();
  ~Mz95V1Board() override;

  // 用户有操作（按键/触摸/唤醒词/配网页面请求）→ 重新计时，避免被自动关机
  static void NotifyUserActivity();

  void ToastOpen(uint32_t timeout_ms, const char *text);
  void ToastOpen(uint32_t timeout_ms, const char *text, lv_color_t text_color);
  void ToastForceClose();

  virtual AudioCodec *GetAudioCodec() override;
  virtual Display *GetDisplay() override;
  virtual Backlight *GetBacklight() override;
  virtual void OnStateChanged() override;
  // 音频服务就绪后的开机自检：低电量时先告警再关机，并阻止后续联网。
  virtual bool OnAudioServiceReady() override;
  // 把电池电量/充电状态提供给状态栏图标和 MCP 设备状态
  virtual bool GetBatteryLevel(int &level, bool &charging, bool &discharging) override;
};
