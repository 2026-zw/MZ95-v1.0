#include "mz95-v1.0.h"
#include "config.h"
#include "device_state.h"
#include "display.h"
#include "display/lv_display.h"
#include "driver/gpio.h"
#if defined(CONFIG_MZ73_LCD_GC9D01N_160X160)
#include "esp_lcd_gc9d01n.h"   // 独立 GC9D01N 驱动（GZP2/AI_LX_GZP2_FP 移植）
#else
#include "esp_lcd_gc9d01.h"    // espressif__esp_lcd_gc9d01 托管组件
#endif
#include "esp_lcd_panel_ops.h"
#include "esp_sleep.h"
#include "hal/gpio_types.h"
#include "hal/lcd_types.h"
#include "misc/lv_color.h"
#include "mz_touch.h"
#include "pm_board_display.hpp"
#include "widgets/label/lv_label.h"
#include <cmath>
#include <cstdio>

#undef TAG
#define TAG "Mz95V1Board"

#include "chat_session/chat_session_manager.h"
#include "mcp/board_mcp.h"

namespace {

// 低电量自动关机的持久化标记（NVS）。独立命名空间，避免和 battery 满电标定混在一起。
constexpr const char *kPowerNvsNamespace = "power";
constexpr const char *kLowBatteryOffKey = "lb_off";
// 开机等待用户按电源键的窗口：电源键与 BOOT 键是同一个键（GPIO0，低有效），
// 手动开机时按键通常还按着，这里再多等一会儿，避免短按松手太快被误判成“充电线自动上电”。
constexpr int kManualPowerOnWindowMs = 2500;
constexpr int kPowerKeyPollMs = 20;

}  // namespace

DECLARE_BOARD(Mz95V1Board);

// Mz95V1Board implementation

#if defined(CONFIG_USE_DEVICE_AEC)
void Mz95V1Board::ToggleRealtimeChatMode() {
  auto &app = Application::GetInstance();
  app.SetAecMode((app.GetAecMode() == kAecOff) ? kAecOnDeviceSide : kAecOff);
  Settings settings("realtime", true);
  settings.SetInt("enable", (app.GetAecMode() == kAecOff) ? 0 : 1);
  ESP_LOGI(TAG, "set realtime enable: %d",
           (app.GetAecMode() == kAecOff) ? 0 : 1);
  app.Schedule([]() {
    auto &app = Application::GetInstance();
    app.Schedule([]() {
      auto &app = Application::GetInstance();
      if (app.GetDeviceState() == kDeviceStateIdle) {
        Application::GetInstance().PlaySound(
            app.GetAecMode() == kAecOff ? Lang::Sounds::OGG_WAKEWORD
                                        : Lang::Sounds::OGG_REALTIME);
      } else {
        app.Schedule([]() {
          auto &app = Application::GetInstance();
          Application::GetInstance().PlaySound(
              app.GetAecMode() == kAecOff ? Lang::Sounds::OGG_WAKEWORD
                                          : Lang::Sounds::OGG_REALTIME);
        });
      }
    });
  });
}
#endif

// --------------------------- 无操作自动关机 ---------------------------
//
// 需求：idle / AP 配网 / 待激活 这三种「待机」状态下，5 分钟没有任何用户操作
// 就自动关机省电；且只在电池供电时关机（插着 DC/USB 当作有人看着）。
// 具体时钟由 AutoShutdownTimer 负责，这里只提供「能不能关」和「怎么关」。

AutoShutdownTimer *Mz95V1Board::auto_shutdown_timer_ = nullptr;

void Mz95V1Board::NotifyUserActivity() {
  if (auto_shutdown_timer_ != nullptr) {
    auto_shutdown_timer_->NotifyActivity();
  }
}

// 原理图：VBUS --R6(1K)--> DC_IN/GPIO16(XTAL_32K_N) --R7(2K)--> GND。
// 插入 DC/USB 时约 3.3V（高电平），拔掉时被 R7 拉到 0V。
// 统一走电源管理器（同一个判据同时给自动关机和电量日志用）；
// 电源管理器还没起来（或未使能）时退化成直接读 IO。
bool Mz95V1Board::IsDcInPowered() {
  if (power_manager_ != nullptr) {
    return power_manager_->IsExternalPower();
  }
  return gpio_get_level(DC_IN_GPIO) == DC_IN_ACTIVE_LEVEL;
}

// 返回 nullptr 表示「现在可以自动关机」，否则返回不能关机的原因。
// 原因只用来看日志，所以都返回静态字符串。
const char *Mz95V1Board::AutoShutdownBlockReason() {
  auto &app = Application::GetInstance();
  auto state = app.GetDeviceState();

  // 1) 只在这三种待机状态下才自动关机，聆听/说话/升级等一律不计时
  if (state != kDeviceStateIdle && state != kDeviceStateWifiConfiguring &&
      state != kDeviceStateActivating) {
    return "not in idle / AP-config / activating";
  }
#ifdef CONFIG_AUTO_SHUTDOWN_BATTERY_ONLY
  // 3) 插着 DC/USB 电源就不关机（串口调试时也是插着的，所以调试要看日志的话
  //    要么用电池，要么临时把 menuconfig 里的“仅电池供电”关掉）
  if (IsDcInPowered()) {
    return "DC/USB powered (battery only)";
  }
#endif
  // 4) 闹钟正在响，不能关
  if (McpAlarm::GetInstance()->IsAlarm()) {
    return "alarm ringing";
  }
  // 5) idle 下还要确认真的闲着：音频通道已关、放音/录音队列都空了。
  //    注意 activating / 配网 状态下设备自己会循环放提示音，那不算「用户操作」，
  //    所以这两种状态不检查音频，否则会一直卡在这里永远不关机。
  if (state == kDeviceStateIdle && !app.CanEnterSleepMode()) {
    return "idle but audio channel/audio busy";
  }
  return nullptr;
}

// MCU_SLEEP 是整机电源保持脚：构造函数里「先上拉 → 置 1 → 再切输出」，
// 正是电源锁存的写法，关机提示音播放完成后拉低即整机断电。
void Mz95V1Board::PowerOff(bool automatic, const std::string_view &sound,
                           int sound_wait_ms) {
  if (power_off_started_.exchange(true)) {
    ESP_LOGW(TAG, "Power off already in progress");
    return;
  }

  automatic_power_off_.store(automatic);
  power_off_sound_wait_ms_ = sound_wait_ms;
  auto &app = Application::GetInstance();
  if (!app.AudioServiceIsInit()) {
    ESP_LOGE(TAG, "Audio service is not initialized, powering off without sound");
    CutPower();
    return;
  }
  app.BeginShutdown(sound);
  ESP_LOGW(TAG, "Power off requested, waiting for shutdown sound");

  const BaseType_t task_created = xTaskCreate(
      [](void *arg) {
        auto self = static_cast<Mz95V1Board *>(arg);
        // 等待音频任务启动后，在硬件电源 MCU 强制断电前结束关机流程。
        vTaskDelay(pdMS_TO_TICKS(100));
        const bool completed =
            Application::GetInstance().GetAudioService().WaitForPlayCompletion(
                self->power_off_sound_wait_ms_);
        if (!completed) {
          ESP_LOGW(TAG, "Shutdown sound did not finish within %d ms",
                   self->power_off_sound_wait_ms_);
        } else {
          vTaskDelay(pdMS_TO_TICKS(150));
        }
        self->CutPower();
        vTaskDelete(nullptr);
      },
      "power_off_wait", 3072, this, 3, nullptr);
  if (task_created != pdPASS) {
    ESP_LOGE(TAG, "Failed to create shutdown wait task, cutting power now");
    CutPower();
  }
}

void Mz95V1Board::CutPower() {
  if (automatic_power_off_.load() && IsDcInPowered()) {
    ESP_LOGW(TAG, "Auto shutdown on USB power: entering deep sleep");
    if (backlight_ != nullptr) {
      backlight_->SetBrightness(0);
    }
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_deep_sleep_start();
  }
  ESP_LOGW(TAG, "Power off: driving MCU_SLEEP(GPIO%d) low", MCU_SLEEP_GPIO);
  gpio_set_level(MCU_SLEEP_GPIO, 0);
  
  ESP_LOGW(TAG, "Power off: shutdown fail by MCU_SLEEP low, retry by (GPIO%d) ", BOOT_BUTTON_GPIO);
  // 硬件问题实测睡眠引脚拉低不会完全断电，拉低BOOT键（GPIO0）才会断电
  gpio_config_t gpio_conf = {0};
  gpio_conf.intr_type = GPIO_INTR_DISABLE;
  gpio_conf.mode = GPIO_MODE_OUTPUT;
  gpio_conf.pin_bit_mask = (1ULL << BOOT_BUTTON_GPIO);
  gpio_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
  gpio_conf.pull_up_en = GPIO_PULLUP_ENABLE;
  gpio_config(&gpio_conf);
  gpio_set_level(BOOT_BUTTON_GPIO, 0);

  // 若电源 MCU 未切断供电，保持关机请求并进入深睡。
  xTaskCreate(
      [](void *arg) {
        auto self = static_cast<Mz95V1Board *>(arg);
        vTaskDelay(pdMS_TO_TICKS(3000));
        ESP_LOGW(TAG, "Still powered 3 s after MCU_SLEEP low, entering deep sleep");
        if (self->backlight_ != nullptr) {
          self->backlight_->SetBrightness(0);
        }
        gpio_set_level(MCU_SLEEP_GPIO, 0);
        gpio_hold_en(MCU_SLEEP_GPIO);
        gpio_deep_sleep_hold_en();
        // esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        // 兜底深睡：电源 MCU 没能断电时（多半是插着 DC/USB），允许再按一次
        // BOOT/电源键（GPIO0 拉低）把整机唤醒。
        // 注意：ESP32-S3 没有 SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP，
        // esp_deep_sleep_enable_gpio_wakeup()/旧版 *_on_hp_periph_powerdown()
        // 在 S3 上都不存在；深睡 GPIO 唤醒只能走 EXT1（要求引脚是 RTC IO，
        // S3 的 GPIO0~21 都满足）。
        esp_err_t wakeup_err = esp_sleep_enable_ext1_wakeup_io(
            1ULL << BOOT_BUTTON_GPIO, ESP_EXT1_WAKEUP_ANY_HIGH);
        if (wakeup_err != ESP_OK) {
          ESP_LOGW(TAG, "Failed to enable GPIO%d deep-sleep wakeup: %s",
                   BOOT_BUTTON_GPIO, esp_err_to_name(wakeup_err));
        }

        esp_deep_sleep_start();
        vTaskDelete(NULL);
      },
      "power_off_fallback", 3072, this, 3, nullptr);
}

void Mz95V1Board::InitializeAutoShutdown() {
  // DC/USB 插入检测脚的配置/日志已经挪到电源管理器里（InitializePowerManager）；
  // 这里只负责「无操作计时 + 怎么关」。
  if (power_manager_ == nullptr) {
    gpio_config_t dc_conf = {};
    dc_conf.pin_bit_mask = (1ULL << DC_IN_GPIO);
    dc_conf.mode = GPIO_MODE_INPUT;
    dc_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    dc_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    dc_conf.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&dc_conf);
  }
  ESP_LOGI(TAG, "DC_IN(GPIO%d) level=%d -> %s powered", DC_IN_GPIO,
           gpio_get_level(DC_IN_GPIO), IsDcInPowered() ? "DC/USB" : "battery");

#ifdef CONFIG_AUTO_SHUTDOWN_ENABLE
  auto_shutdown_timer_ = new AutoShutdownTimer(CONFIG_AUTO_SHUTDOWN_TIMEOUT_SECONDS);
  auto_shutdown_timer_->SetBlockReasonProvider(
      [this]() { return AutoShutdownBlockReason(); });
  auto_shutdown_timer_->OnShutdown([this]() {
    Application::GetInstance().Schedule([this]() { PowerOff(true); });
  });
  auto_shutdown_timer_->SetEnabled(true);
  ESP_LOGI(TAG, "Auto shutdown: %d s idle timeout, mode=%s",
           CONFIG_AUTO_SHUTDOWN_TIMEOUT_SECONDS,
#ifdef CONFIG_AUTO_SHUTDOWN_BATTERY_ONLY
           "battery only (on DC/USB it will NOT power off)"
#else
           "any power source"
#endif
  );
#else
  ESP_LOGW(TAG, "Auto shutdown is disabled by menuconfig");
#endif
}

// ===================== G sensor：SC7A20 =====================
//
// 一比一复刻同厂已跑通 SC7A20 的实现：
//   D:\mz83-klxj-s3\firmware\zuowei_v2\mz88-xn-s3\mz88_xn_s3.cc
//      └─ Mz88XnS3Board::InitializeSc7a20()          （初始化流程照抄）
//   D:\mz83-klxj-s3\main\boards\common\sc7a20.{h,cc} （驱动照抄本目录 sc7a20.*）
// 那块板的注释里记了真机调试细节（"电机转动时电机 EMI 干扰 I2C 导致 Interrupt WDT"、
// "实测：单次摇晃触发 5s"），可以确认这颗芯片在那套硬件上真的读出过数据。
//
// 与参考实现的差异只有一处，在下面标注了：
//   参考实现后面接的是摇晃检测，这里按需求只做周期打印（X/Y/Z + 合加速度 G）；
//   初始化流程、I2C 参数、寄存器、地址重试全部照抄。
void Mz95V1Board::InitializeGSensor() {
#ifdef CONFIG_GSENSOR_ENABLE
  i2c_master_bus_config_t i2c_bus_config = {};
  i2c_bus_config.i2c_port = GSENSOR_I2C_PORT;  // = I2C_NUM_1，与参考实现一致
  i2c_bus_config.sda_io_num = I2C_SDA_GPIO;    // GPIO45
  i2c_bus_config.scl_io_num = I2C_SCL_GPIO;    // GPIO46
  i2c_bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
  i2c_bus_config.glitch_ignore_cnt = 7;
  i2c_bus_config.flags.enable_internal_pullup = true;

  esp_err_t ret = i2c_new_master_bus(&i2c_bus_config, &i2c_bus_);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to init I2C bus: %s", esp_err_to_name(ret));
    i2c_bus_ = nullptr;
    return;
  }
  ESP_LOGI(TAG, "I2C bus initialized (SDA=%d, SCL=%d)", I2C_SDA_GPIO, I2C_SCL_GPIO);

  ESP_LOGI(TAG, "Scanning I2C bus...");
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    if (i2c_master_probe(i2c_bus_, addr, 100) == ESP_OK) {
      ESP_LOGI(TAG, "  Found device at 0x%02X", addr);
    }
  }
  ESP_LOGI(TAG, "I2C scan complete");

  sc7a20_ = new Sc7a20(i2c_bus_);
  if (!sc7a20_->Initialize()) {
    ESP_LOGW(TAG, "SC7A20 not found at 0x18, trying 0x19...");
    delete sc7a20_;
    sc7a20_ = new Sc7a20(i2c_bus_, 0x19);
    if (!sc7a20_->Initialize()) {
      ESP_LOGE(TAG, "SC7A20 init failed, sensor not found");
      delete sc7a20_;
      sc7a20_ = nullptr;
      return;
    }
  }

  // ---- 本工程差异：参考实现这里接摇晃检测，我们只做周期打印 ----
  esp_timer_create_args_t timer_args = {};
  timer_args.callback = [](void *arg) { static_cast<Mz95V1Board *>(arg)->LogGSensor(); };
  timer_args.arg = this;
  timer_args.dispatch_method = ESP_TIMER_TASK;
  timer_args.name = "sc7a20_timer";
  timer_args.skip_unhandled_events = true;
  ESP_ERROR_CHECK(esp_timer_create(&timer_args, &sc7a20_timer_));
  ESP_ERROR_CHECK(esp_timer_start_periodic(
      sc7a20_timer_, (uint64_t)CONFIG_GSENSOR_LOG_INTERVAL_SECONDS * 1000 * 1000));
  ESP_LOGI(TAG, "SC7A20: logging every %d s", CONFIG_GSENSOR_LOG_INTERVAL_SECONDS);
  LogGSensor();  // 开机先打一条
#else
  ESP_LOGW(TAG, "G sensor is disabled by menuconfig");
#endif
}

void Mz95V1Board::LogGSensor() {
  if (sc7a20_ == nullptr) {
    return;
  }
  float x = 0.0f, y = 0.0f, z = 0.0f;
  if (!sc7a20_->ReadAcceleration(x, y, z)) {
    ESP_LOGW(TAG, "SC7A20: read failed (no new data, or no ACK on I2C)");
    return;
  }
  const float g = sqrtf(x * x + y * y + z * z);
  ESP_LOGI(TAG, "GSensor: X=%+.3fg Y=%+.3fg Z=%+.3fg G=%.3fg", x, y, z, g);
}

// --------------------------- 电源管理 ---------------------------
//
// 采样点：VBAT_DET(GPIO8=ADC1_CH7)，分压 R19 5.1K / R20 10K；
// 外接电源判据：DC_IN(GPIO16)。
// 三条策略：
//   1) 每 1 秒采一次，每 10 秒（CONFIG_POWER_LOG_INTERVAL_SECONDS）打一条电量日志
//   2) 低压保护：电池供电且电压 <3300mV 持续 10 秒 → 整机断电（可 menuconfig 关掉）
//   3) 电量/充电状态喂给状态栏电池图标和 MCP 设备状态
void Mz95V1Board::InitializePowerManager() {
#ifdef CONFIG_POWER_MANAGEMENT_ENABLE
  power_manager_ = new Mz95PowerManager(
      DC_IN_GPIO, (adc_channel_t)VBAT_DET_ADC_CHANNEL, VBAT_DET_DIVIDER_UPPER_KOHM,
      VBAT_DET_DIVIDER_LOWER_KOHM, CONFIG_BATTERY_FULL_MV);
  power_manager_->SetLogIntervalSeconds(CONFIG_POWER_LOG_INTERVAL_SECONDS);
  power_manager_->OnStatusChange([this](int percent, bool external_power) {
    ESP_LOGI(TAG, "External power detected: %d, battery=%d%%",
             external_power, percent);
    if (display_ == nullptr) {
      return;
    }
    static_cast<PmBoardDisplay *>(display_)->PostBatteryStatus(
        percent, external_power);
  });

  // 1Hz 电量采样：<=25% 进入空电状态，播报后给 10 秒倒计时，插线则取消。
  power_manager_->OnBatterySample([this](const Mz95PowerManager::Status &st) {
    // 音频服务就绪前不在这里处理：开机低电量由 OnAudioServiceReady() 统一触发。
    if (!audio_service_ready_.load()) {
      return;
    }
#ifdef CONFIG_POWER_DEBUG_DISPLAY
    // 电量调试显示模式：每秒刷新屏幕上的实时百分比 + 电池图标，
    // 不受聆听/说话/配网状态影响（配网二维码会被盖住，调试时注意）。
    if (st.valid && display_ != nullptr) {
      static_cast<PmBoardDisplay *>(display_)->PostBatteryStatus(st.level, st.external_power);
    }
#else
    // 充电时电池图标常驻：电量跨档（25/50/75/100）才重绘一次。
    if (st.valid && st.external_power && display_ != nullptr) {
      const int stage = PmBoardDisplay::PercentToBarLevel(st.level);
      if (stage != last_charging_stage_) {
        last_charging_stage_ = stage;
        static_cast<PmBoardDisplay *>(display_)->PostBatteryStatus(st.level, true);
      }
    } else if (!st.external_power) {
      last_charging_stage_ = -1;
    }
#endif

    if (!st.valid) {
      CancelLowBatteryCountdown(false);
      return;
    }
    if (st.external_power) {
      // 插着充电线：取消倒计时，不再判断低电。
      CancelLowBatteryCountdown(true);
      return;
    }
    if (st.level >= kLowBatteryPercent) {
      // 25% 仍显示 1 格；低于 25%（<=24）才进入低电倒计时。
      CancelLowBatteryCountdown(false);
      return;
    }
    if (!low_battery_countdown_active_) {
      BeginLowBatteryCountdown();
      return;
    }
    low_battery_grace_ticks_++;
    const int remain = kLowBatteryGraceSeconds - low_battery_grace_ticks_;
    if (remain > 0) {
      if (display_ != nullptr) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "电量低，请插充电\n%d 秒后关机", remain);
        static_cast<PmBoardDisplay *>(display_)->UpdateWarningText(buf);
      }
      return;
    }
    ExpireLowBatteryCountdown();
  });

#ifdef CONFIG_BATTERY_LOW_VOLTAGE_SHUTDOWN
  power_manager_->EnableLowVoltageShutdown(CONFIG_BATTERY_LOW_VOLTAGE_MV,
                                           CONFIG_BATTERY_LOW_VOLTAGE_SECONDS);
  // 过放保护也先走「低电量告警 + 语音」流程，避免直接黑屏断电。
  power_manager_->OnLowVoltageShutdown([this]() {
    RequestLowBatteryShutdown(false);
  });
#endif

  power_manager_->Init();
  // 开机立刻打一条，不用等 10 秒
  power_manager_->LogOnce("boot");
  ESP_LOGI(TAG, "Power management: log every %d s, full=%dmV",
           CONFIG_POWER_LOG_INTERVAL_SECONDS, CONFIG_BATTERY_FULL_MV);
#else
  ESP_LOGW(TAG, "Power management is disabled by menuconfig");
#endif
}

bool Mz95V1Board::GetBatteryLevel(int &level, bool &charging, bool &discharging) {
  if (power_manager_ == nullptr || !power_manager_->HasSample() ||
      !power_manager_->status().valid) {
    // 没采到有效电压（没接电池 / 分压没焊）时就不显示电池图标
    return false;
  }
  charging = power_manager_->IsExternalPower();
  discharging = !charging;
  // 对外（语音问答/MCP/设备状态）也只报四档 25/50/75/100，和界面分格一致。
  const int raw_level = power_manager_->GetLevel();
  level = raw_level < 50 ? 25 : (raw_level < 75 ? 50 : (raw_level < 100 ? 75 : 100));
  return true;
}

// --------------------------- 低电量保护 ---------------------------
// 需求：
//   1) 运行中电量 <=10%：先显示「插入充电线」时的电池动画 + 播报低电量提醒，再走正常关机流程；
//   2) 低电量时用户尝试开机：同样显示电池动画 + 播报低电量提醒，随后自动关机。
// 注意：这里只处理「电池供电」；插着 DC/USB 充电时不做低电量关机。
bool Mz95V1Board::OnAudioServiceReady() {
  audio_service_ready_.store(true);
  if (power_manager_ == nullptr || IsDcInPowered()) {
    return true;
  }
  const auto &st = power_manager_->status();
  if (!st.valid) {
    ESP_LOGW(TAG, "Boot battery sample invalid, skip low-battery check");
    return true;
  }
  if (st.level >= kLowBatteryPercent) {
    return true;
  }

  ESP_LOGW(TAG, "Boot with low battery: %d%% (<%d%%), start %d s countdown",
           st.level, kLowBatteryPercent, kLowBatteryGraceSeconds);
  BeginLowBatteryCountdown();
  // 继续正常启动：10 秒内插上充电线可以取消关机。
  return true;
}

void Mz95V1Board::RequestLowBatteryShutdown(bool at_boot) {
  if (!audio_service_ready_.load()) {
    ESP_LOGW(TAG, "Audio service not ready, defer low-battery shutdown");
    return;
  }
  if (low_battery_shutdown_started_.exchange(true)) {
    return;
  }
  low_battery_at_boot_.store(at_boot);

  // 在独立任务里做「显示告警 -> 播报 -> 关机」，避免阻塞电源采样定时器。
  const BaseType_t task_created = xTaskCreate(
      [](void *arg) {
        auto self = static_cast<Mz95V1Board *>(arg);
        self->RunLowBatteryShutdown();
        vTaskDelete(nullptr);
      },
      "low_battery_off", 6144, this, 4, nullptr);
  if (task_created != pdPASS) {
    ESP_LOGE(TAG, "Failed to create low battery task, shutting down now");
    RunLowBatteryShutdown();
  }
}

void Mz95V1Board::RunLowBatteryShutdown() {
  const bool at_boot = low_battery_at_boot_.load();

  if (display_ != nullptr) {
    // 低电量提醒不再显示文字，改为复用「插入充电线」时的电池动画。
    // force=true 保证开机动画还没结束时也能立即看到电池动画。
    const int percent = power_manager_ != nullptr ? power_manager_->GetLevel() : 0;
    static_cast<PmBoardDisplay *>(display_)->PostBatteryStatus(percent, true, true);
  }
  // 给 LVGL 一帧时间把电池动画画出来，再开始播报。
  vTaskDelay(pdMS_TO_TICKS(150));

  ESP_LOGW(TAG, "Low battery%s, playing low battery prompt then powering off",
           at_boot ? " at boot" : "");

  // 记下「这次是低电量自动关机」：之后电源 MCU 会因为插充电线自己给整机上电，
  // 开机时靠这个标志把这种非用户触发的上电压回去（见 HandleLowBatteryPowerOnGuard）。
  {
    Settings settings(kPowerNvsNamespace, true);
    settings.SetInt(kLowBatteryOffKey, 1);
  }

  PowerOff(false, Lang::Sounds::OGG_LOW_BATTERY_SHUTDOWN, kLowBatterySoundWaitMs);
}

// ------------------- 低电倒计时（开机/运行统一） -------------------
// <=25% 进入空电状态：先播低电语音，再给 10 秒插线；期间插线取消，超时断电。
void Mz95V1Board::BeginLowBatteryCountdown() {
  if (low_battery_shutdown_started_.load() || low_battery_countdown_active_) {
    return;
  }
  low_battery_countdown_active_ = true;
  low_battery_grace_ticks_ = 0;
  const int level = power_manager_ != nullptr ? power_manager_->GetLevel() : 0;
  ESP_LOGW(TAG, "Low battery %d%% (<= %d%%), %d s to plug in charger",
           level, kLowBatteryPercent, kLowBatteryGraceSeconds);
  if (display_ != nullptr) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "电量低，请插充电\n%d 秒后关机",
                  kLowBatteryGraceSeconds);
    display_->ShowWarning(buf, 0);  // 0 = 常驻，由 1Hz 采样更新文字
  }
  // 语音先播，倒计时由 1Hz 采样推进。
  Application::GetInstance().PlaySound(Lang::Sounds::OGG_LOW_BATTERY_SHUTDOWN);
}

void Mz95V1Board::CancelLowBatteryCountdown(bool charger_connected) {
  if (!low_battery_countdown_active_) {
    return;
  }
  low_battery_countdown_active_ = false;
  low_battery_grace_ticks_ = 0;
  if (display_ != nullptr) {
    if (charger_connected) {
      display_->ShowWarning("已连接充电，已取消关机", 2000);
    } else {
      static_cast<PmBoardDisplay *>(display_)->HideWarning();
    }
  }
  ESP_LOGI(TAG, "Low battery countdown cancelled (%s)",
           charger_connected ? "charger connected" : "battery recovered");
}

void Mz95V1Board::ExpireLowBatteryCountdown() {
  if (!low_battery_countdown_active_) {
    return;
  }
  if (IsDcInPowered()) {
    CancelLowBatteryCountdown(true);
    return;
  }
  low_battery_countdown_active_ = false;
  if (low_battery_shutdown_started_.exchange(true)) {
    return;
  }
  ESP_LOGE(TAG, "Low battery: %d s countdown expired, power off",
           kLowBatteryGraceSeconds);
  if (display_ != nullptr) {
    static_cast<PmBoardDisplay *>(display_)->HideWarning();
  }
  // 记录「这次是低电自动关机」，避免下次插线自动开机。
  {
    Settings settings(kPowerNvsNamespace, true);
    settings.SetInt(kLowBatteryOffKey, 1);
  }
  Application::GetInstance().Schedule([this]() {
    power_off_started_.store(true);
    automatic_power_off_.store(false);
    CutPower();
  });
}

// ------------------- 低电量关机后「插充电线不自动开机」 -------------------
//
// 电源 MCU(CA51M550S1A) 在插入 DC/USB 时会自行给整机上电，ESP32 侧改不了它，
// 所以只能在上电后判断「这次是不是用户按电源键开的机」：
//   · 上次关机标志为 0        → 正常开机；
//   · 标志为 1 且检测到按键    → 用户手动开机，清标志后正常开机；
//   · 标志为 1 且没有按键      → 充电线自动上电，立刻断电并保持关机状态。
// 标志在低电量关机写 NVS（Namespace "power"，Key "lb_off"），手动开机时清除。
void Mz95V1Board::HandleLowBatteryPowerOnGuard() {
  bool low_battery_off = false;
  {
    Settings settings(kPowerNvsNamespace, false);
    low_battery_off = settings.GetInt(kLowBatteryOffKey, 0) != 0;
  }
  if (!low_battery_off) {
    return;
  }

  ESP_LOGW(TAG, "Last power-off was low battery: wait %d ms for power key",
           kManualPowerOnWindowMs);
  if (!WaitForPowerKeyPress(kManualPowerOnWindowMs)) {
    ESP_LOGW(TAG, "No power key detected: powered by charger, stay off");
    StayOffUntilPowerKey();  // MCU 正常断电时不再返回
    return;
  }

  Settings settings(kPowerNvsNamespace, true);
  settings.SetInt(kLowBatteryOffKey, 0);
  ESP_LOGI(TAG, "Manual power-on confirmed, low-battery lock cleared");
}

bool Mz95V1Board::WaitForPowerKeyPress(int timeout_ms) {
  if (BOOT_BUTTON_GPIO == GPIO_NUM_NC) {
    return true;  // 没有电源键就别拦，避免机器开不了机
  }
  if (gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
    return true;  // 开机瞬间按键还按着
  }
  const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
  while (xTaskGetTickCount() < deadline) {
    if (gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(kPowerKeyPollMs));
  }
  return false;
}

void Mz95V1Board::StayOffUntilPowerKey() {
  // 与 CutPower 同样的断电方式：MCU_SLEEP 拉低 = 整机断电。
  // 之后轮询电源键：MCU 真的切断供电时这里会跟着掉电；万一 MCU 没断电，
  // 用户按电源键也能继续正常开机，不会把机器锁死。
  gpio_set_level(MCU_SLEEP_GPIO, 0);
  
  ESP_LOGW(TAG, "Power off: shutdown fail by MCU_SLEEP low, retry by (GPIO%d) ", BOOT_BUTTON_GPIO);
  // 硬件问题实测睡眠引脚拉低不会完全断电，拉低BOOT键（GPIO0）才会断电
  gpio_config_t gpio_conf = {0};
  gpio_conf.intr_type = GPIO_INTR_DISABLE;
  gpio_conf.mode = GPIO_MODE_OUTPUT;
  gpio_conf.pin_bit_mask = (1ULL << BOOT_BUTTON_GPIO);
  gpio_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
  gpio_conf.pull_up_en = GPIO_PULLUP_ENABLE;
  gpio_config(&gpio_conf);
  gpio_set_level(BOOT_BUTTON_GPIO, 0);

  int waited_ms = 0;
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(kPowerKeyPollMs));
    waited_ms += kPowerKeyPollMs;
    if (BOOT_BUTTON_GPIO != GPIO_NUM_NC && gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
      ESP_LOGW(TAG, "Power key pressed while staying off: resume boot");
      gpio_set_level(MCU_SLEEP_GPIO, 1);
      Settings settings(kPowerNvsNamespace, true);
      settings.SetInt(kLowBatteryOffKey, 0);
      return;
    }
    if (waited_ms % 5000 == 0) {
      ESP_LOGW(TAG, "Staying off, waiting for power key (%d s)", waited_ms / 1000);
    }
  }
}


void Mz95V1Board::ForceIdle() {
  auto state = Application::GetInstance().GetDeviceState();
  if (state == kDeviceStateListening) {
    Application::GetInstance().ToggleChatState();
  } else if (state == kDeviceStateSpeaking) {
    Application::GetInstance().AbortSpeaking(kAbortReasonNone);
    Application::GetInstance().Close();
  }
}

void Mz95V1Board::InitializeButtons() {
  if (boot_button_) {
    boot_button_->OnPressUp([this]() {
      if (!boot_button_swallow_press_) {
        boot_button_swallow_press_ = true;
      }
    });

    boot_button_->OnClick([this]() {
      if (!boot_button_swallow_press_) {
        ESP_LOGI(TAG, "BOOT Click ignored (power-on key still held)");
        return;
      }
      NotifyUserActivity();
      ESP_LOGI(TAG, "BOOT click: DC_IN=%d, shutdown=%d",
               gpio_get_level(DC_IN_GPIO), power_off_started_.load());
      if (power_off_started_.load()) {
        return;
      }
      auto &app = Application::GetInstance();

      if (McpAlarm::GetInstance()->IsAlarm()) {
        McpAlarm::GetInstance()->StopAlarm();
      }

      if (app.GetDeviceState() == kDeviceStateWifiConfiguring &&
          !SsidManager::GetInstance().GetSsidList().empty()) {
        app.Reboot();
      }
      app.ToggleChatState("请只回复两个字：我在呢。无需补充其他内容。");
    });
    boot_button_->OnLongPress([this]() {
      if (!boot_button_swallow_press_) {
        ESP_LOGI(TAG, "BOOT long press ignored (power-on key still held)");
        return;
      }
      ESP_LOGW(TAG, "BOOT long press: DC_IN=%d, requesting power off",
               gpio_get_level(DC_IN_GPIO));
      Application::GetInstance().Schedule([this]() {
        PowerOff();
      });
    });
    boot_button_->OnPressRepeaDone([this](uint16_t count) {
      if (!boot_button_swallow_press_) {
        ESP_LOGI(TAG, "BOOT PressRepeatDone ignored (power-on key still held)");
        return;
      }
      NotifyUserActivity();
      if (power_off_started_.load()) {
        return;
      }
      if (count < 3 || count == 4) {
        return;
      }

      if (count == 3) {
        Application::GetInstance().Schedule([this]() {
          if (!power_off_started_.load() && GetNetworkType() == NetworkType::WIFI) {
            ESP_LOGI(TAG, "BOOT triple click: entering Wi-Fi configuration");
            static_cast<WifiBoard&>(GetCurrentBoard()).ResetWifiConfiguration();
          }
        });
        return;
      }

#ifdef CONFIG_USE_CUSTOM_OTA
      auto &app = Application::GetInstance();
      if (app.GetDeviceState() != kDeviceStateUpgrading) {
        app.StartCheckNewVersionForCustom();
      }
#endif
    });
  }
}

void Mz95V1Board::InitializeSpi() {
  spi_bus_config_t buscfg = {};
  buscfg.mosi_io_num = LCD_SDA_GPIO;
  buscfg.miso_io_num = GPIO_NUM_NC;
  buscfg.sclk_io_num = LCD_CLK_GPIO;
  buscfg.quadwp_io_num = GPIO_NUM_NC;
  buscfg.quadhd_io_num = GPIO_NUM_NC;
  buscfg.max_transfer_sz = 0;
  buscfg.flags = SPICOMMON_BUSFLAG_SLAVE;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
}

void Mz95V1Board::InitializeLcdDisplay() {
  esp_lcd_panel_io_handle_t panel_io = nullptr;
  esp_lcd_panel_handle_t panel = nullptr;
  esp_lcd_panel_io_spi_config_t io_config = {};

  io_config.cs_gpio_num = LCD_CS_GPIO;
  io_config.dc_gpio_num = LCD_DC_GPIO;
  io_config.spi_mode = DISPLAY_SPI_MODE;
  io_config.pclk_hz = DISPLAY_PCLK_HZ;
  io_config.trans_queue_depth = 4;
  io_config.lcd_cmd_bits = 8;
  io_config.lcd_param_bits = 8;

  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &panel_io));

  esp_lcd_panel_dev_config_t panel_config = {};
  panel_config.reset_gpio_num = LCD_RESET_GPIO;
  panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
  panel_config.data_endian = LCD_RGB_DATA_ENDIAN_BIG;
  panel_config.bits_per_pixel = 16;

  // 面板驱动由 menuconfig 的 LCD Resolution 选择（尺寸/镜像/颜色/时序见 config.h）
#if defined(CONFIG_MZ73_LCD_GC9D01N_160X160)
  // 独立 GC9D01N 驱动：内置 GZP2(AI_LX_GZP2_FP) 实测可点亮的初始化序列
  ESP_ERROR_CHECK(esp_lcd_new_panel_gc9d01n(panel_io, &panel_config, &panel));
#else
  // GC9D01 160x160（espressif__esp_lcd_gc9d01 托管组件）
  ESP_ERROR_CHECK(esp_lcd_new_panel_gc9d01(panel_io, &panel_config, &panel));
#endif

  esp_lcd_panel_reset(panel);
  esp_lcd_panel_init(panel);
  esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
  esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
  esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

  int angle = 0;
  AngleMap angle_map_ = {(angle) % 360, (angle + 90) % 360, (angle + 180) % 360,
                         (angle + 270) % 360};

  display_ = new PmBoardDisplay(panel_io, panel, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y,
                                DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y,
                                DISPLAY_SWAP_XY, angle_map_);
}

void Mz95V1Board::InitializeBacklight() {
  xTaskCreate(
      [](void *arg) {
        vTaskDelay(pdMS_TO_TICKS(300));
        auto backlight_ = (Backlight **)arg;
        gpio_set_pull_mode(LCD_BL_GPIO, GPIO_PULLUP_PULLDOWN);
        *backlight_ =
            new PwmBacklight(LCD_BL_GPIO, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        (*backlight_)->RestoreBrightness();
        vTaskDelete(NULL);
      },
      "backlight_init", 1024 * 2, &backlight_, 1, NULL);
}

void Mz95V1Board::InitializeMotors() {
  // GPIO14 = MOTO1_EN -> 震动马达（普通GPIO高低电平控制）
  gpio_config_t io_conf = {};
  io_conf.intr_type = GPIO_INTR_DISABLE;
  io_conf.mode = GPIO_MODE_OUTPUT;
  io_conf.pull_down_en = GPIO_PULLDOWN_ENABLE;  // 下拉，确保上电为低
  io_conf.pull_up_en = GPIO_PULLUP_DISABLE;

  io_conf.pin_bit_mask = (1ULL << MOTO1_EN);
  gpio_config(&io_conf);
  gpio_set_level(MOTO1_EN, 0);

  ESP_LOGI(TAG, "motors init: vibrate(GPIO%d)", MOTO1_EN);

  // 上电自检：震动马达短抖 200ms
  gpio_set_level(MOTO1_EN, 1);
  vTaskDelay(pdMS_TO_TICKS(200));
  gpio_set_level(MOTO1_EN, 0);
}

Mz95V1Board::Mz95V1Board()
    : DualNetworkBoard(GPIO_NUM_NC, GPIO_NUM_NC) {
  if (BOOT_BUTTON_GPIO != -1) {
    // 硬件电源 MCU 约 3 秒后会强制断电，软件需提前启动关机提示音。
    constexpr uint16_t kBootButtonShortPressMs = 300;
    boot_button_ = new Button(BOOT_BUTTON_GPIO, false, 1000, kBootButtonShortPressMs);
  }
  gpio_set_pull_mode(MCU_SLEEP_GPIO, GPIO_PULLUP_ONLY);
  gpio_set_level(MCU_SLEEP_GPIO, 1);
  gpio_set_direction(MCU_SLEEP_GPIO, GPIO_MODE_OUTPUT);
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis(MCU_SLEEP_GPIO);
  ESP_LOGI(TAG, "Boot reset reason=%d", static_cast<int>(esp_reset_reason()));

  // 低电量自动关机后的充电线自动上电要拦掉：必须在初始化显示/音频之前判断，
  // 这样「不自动开机」时用户看不到开机动画、也听不到开机提示音。
  HandleLowBatteryPowerOnGuard();

  audio_codec_ = new VbAduioCodec(CODEC_TX_GPIO, CODEC_RX_GPIO);

  InitializeSpi();
  InitializeLcdDisplay();
  InitializeBacklight();

  chat_session_manager_ = new ChatSessionManager(DEVICE_MCP_SERVER_BASE, DEVICE_MCP_AUTH_TOKEN);
  chat_session_manager_->Initialize();
  static_cast<PmBoardDisplay*>(display_)->SetChatSessionManager(chat_session_manager_);
  board_mcp_ = new BoardMcp(chat_session_manager_, DEVICE_MCP_SERVER_BASE, DEVICE_MCP_AUTH_TOKEN);
  board_mcp_->Start();

#if defined(CONFIG_USE_DEVICE_AEC)
  Settings settings("realtime", false);
#ifdef CONFIG_DEVICE_AEC_DEFAULT_OFF
  bool realtime_chat_enabled = settings.GetInt("enable", false);
#else
  bool realtime_chat_enabled = settings.GetInt("enable", true);
#endif
  auto &app = Application::GetInstance();
  if (realtime_chat_enabled) {
    app.SetAecMode(kAecOnDeviceSide, false);
  } else {
    app.SetAecMode(kAecOff, false);
  }
#endif

  McpAlarm::GetInstance()->Init();
  McpAlarm::GetInstance()->SetOnAlarmCallback(
      [this](int time, const std::string &name) {
        std::string text;
        if (name == "") {
          text = "闹钟提醒";
        } else {
          char buf[128];
          snprintf(buf, sizeof(buf), "闹钟提醒：%s", name.c_str());
          text = buf;
        }
        is_alarm_ringing_ = true;
        Application::GetInstance().Schedule([this, text]() {
          ((PmBoardDisplay *)display_)->StopIdleTimer();
          if (this->display_ != nullptr) {
            DisplayLockGuard lock(this->display_);
            app_toast_show(text.c_str(), 60000);
          }
        });
      });
  McpAlarm::GetInstance()->SetOnAlarmStopCallback([this]() {
    is_alarm_ringing_ = false;
    Application::GetInstance().Schedule([this]() {
      if (Application::GetInstance().GetDeviceState() == kDeviceStateIdle) {
        ((PmBoardDisplay *)display_)->StartIdleTimer();
      }
      if (this->display_ != nullptr) {
        DisplayLockGuard lock(this->display_);
        app_toast_cancel_all();
      }
    });
  });
  McpOtaChecker::GetInstance()->Init();
  McpAecController::GetInstance().Init();

  InitializeButtons();
  InitializeMotors();         // GPIO14 震动马达
  InitializeGSensor();        // G sensor：SC7A20，默认 3s 打印一次
  InitializePowerManager();   // 电池电压/外部电源/低压保护（默认 10s 打印一次电量）
  InitializeAutoShutdown();   // 待机无操作自动关机（MCU_SLEEP/GPIO1 断电）

  mz_touch_init(TOUCH_TX, [](uint8_t key_state) {
    static uint8_t last_pressed = 0;

    // 只在真实按下或松开时重置无操作计时，空闲帧不计入用户操作。
    if (key_state != last_pressed) {
      Mz95V1Board::NotifyUserActivity();
    }

    if (key_state != 0 && last_pressed == 0) {
      if (key_state & 0x01) {
        // 触摸键0 → 震动马达短震（放到独立任务，避免阻塞触摸帧解析）
        xTaskCreate([](void* arg) {
          gpio_set_level(MOTO1_EN, 1);
          vTaskDelay(pdMS_TO_TICKS(200));
          gpio_set_level(MOTO1_EN, 0);
          vTaskDelete(NULL);
        }, "vibrate", 2048, NULL, 3, NULL);
        ESP_LOGI(TAG, "touch key0 -> vibrate 200ms");
        // DIAG(spk): 喇叭无声定位用 —— 重发唤醒词查询，日志里若紧接着出现
        // "vb6824: VB6824_CMD_SEND_GET_WAKEUP_WORD: 0280" 说明 ESP→模块 TX 通路正常。
        vb6824_query_wakeup_word();
      } else if (key_state & 0x02) {
        // 触摸键1：MZ95 无对应执行器（mz73 上映射右手舵机）
        ESP_LOGI(TAG, "touch key1 -> no actuator on MZ95");
      } else if (key_state & 0x04) {
        // 触摸键2：MZ95 无对应执行器（mz73 上映射左手舵机）
        ESP_LOGI(TAG, "touch key2 -> no actuator on MZ95");
      }
    }

    last_pressed = key_state;
  });

  // ESP-SR 负责唤醒；VB6824 仅保留“开始配网”语音命令。
  audio_codec_->OnWakeUp([this](std::string command) {
    NotifyUserActivity();
    ESP_LOGI(TAG, "VB6824 voice command: %s", command.c_str());
    if (command == "开始配网") {
      if (GetNetworkType() == NetworkType::WIFI) {
        static_cast<WifiBoard&>(GetCurrentBoard()).ResetWifiConfiguration();
      }
    }
  });

#ifdef CONFIG_NET_STA_SOUNDS
    esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID,
        [](void *event_handler_arg, esp_event_base_t event_base,
           int32_t event_id, void *event_data) {
          static bool conn_status = false;
          if (event_id == WIFI_EVENT_STA_CONNECTED) {
            if (conn_status == false) {
              conn_status = true;
              Application::GetInstance().PlaySound(
                  Lang::Sounds::OGG_NET_CONNECT);
            }
          } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            if (conn_status == true) {
              conn_status = false;
              Application::GetInstance().PlaySound(
                  Lang::Sounds::OGG_NET_DISCONNECT);
            }
          }
        },
        NULL);
#endif
}

Mz95V1Board::~Mz95V1Board() {
  static_cast<PmBoardDisplay*>(display_)->SetChatSessionManager(nullptr);
  delete board_mcp_;
  delete chat_session_manager_;
}

AudioCodec *Mz95V1Board::GetAudioCodec() { return (AudioCodec *)audio_codec_; }

Display *Mz95V1Board::GetDisplay() { return display_; }

Backlight *Mz95V1Board::GetBacklight() { return backlight_; }

void Mz95V1Board::OnStateChanged() {
  auto state = Application::GetInstance().GetDeviceState();

  auto* display = static_cast<PmBoardDisplay*>(display_);
  if (state == kDeviceStateWifiConfiguring) {
    display->ShowWifiConfigUuidQr(GetUuid());
  } else {
    display->HideWifiConfigUuidQr();
  }

  // 充电时电池图标常驻；聆听/说话/配网时让出屏幕，显示回表情或二维码。
  display->SetBatteryOverlaySuppressed(
      state == kDeviceStateListening || state == kDeviceStateSpeaking ||
      state == kDeviceStateWifiConfiguring);

  if (state == kDeviceStateIdle) {
    display->StartIdleTimer();
    // 产品要求：开机不再显示 UUID 二维码，只在配网状态（上方
    // ShowWifiConfigUuidQr）显示。需要恢复时把下面几行取消注释即可。
    // bool network_ready = WifiStation::GetInstance().IsConnected();
    // if (GetNetworkType() == NetworkType::ML307) {
    //   auto* modem = static_cast<AtModem*>(GetNetwork());
    //   network_ready = modem != nullptr && modem->network_ready();
    // }
    // if (network_ready) {
    //   display->RequestStartupUuidQr(GetUuid());
    // }
  } else {
    display->StopIdleTimer();
  }

  display->PostDeviceState((int)state);
}

void Mz95V1Board::ToastOpen(uint32_t timeout_ms, const char *text) {
  if (GetDisplay() == nullptr || GetDisplay()->GetTheme() == nullptr) {
    return;
  }

  lv_color_t text_color = LvglThemeManager::GetInstance()
                              .GetTheme(GetDisplay()->GetTheme()->name())
                              ->text_color();
  ToastOpen(timeout_ms, text, text_color);
}

void Mz95V1Board::ToastOpen(uint32_t timeout_ms, const char *text,
                            lv_color_t text_color) {
  if (toast_cont != NULL && toast_label != NULL) {
    return;
  }
  if (display_ == nullptr) {
    return;
  }

  if (toast_timer_ == nullptr) {
    esp_timer_create_args_t timer_args = {
        .callback =
            [](void *arg) {
              Mz95V1Board *board = static_cast<Mz95V1Board *>(arg);
              DisplayLockGuard lock(board->display_);
              board->ToastForceClose();
              ESP_LOGI(TAG, "________________ToastOpen timer ended");
            },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "toast_timer",
        .skip_unhandled_events = true,
    };
    esp_timer_create(&timer_args, &toast_timer_);
  }

  toast_cont = lv_obj_create(lv_layer_top());
  lv_obj_set_size(toast_cont, LV_HOR_RES * 2 / 3, LV_SIZE_CONTENT);
  lv_obj_align(toast_cont, LV_ALIGN_BOTTOM_MID, 0, -12);
  lv_obj_remove_flag(toast_cont, LV_OBJ_FLAG_SCROLLABLE);

  toast_label = lv_label_create(toast_cont);
  lv_obj_set_width(toast_label, LV_HOR_RES * 2 / 3 - 16);
  lv_obj_center(toast_label);
  lv_label_set_text(toast_label, text);
  lv_obj_set_style_text_align(toast_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(toast_label, LV_LABEL_LONG_SCROLL);

  if (GetDisplay() == nullptr || GetDisplay()->GetTheme() == nullptr) {
    return;
  }

  if (GetDisplay()->GetTheme()->name() == "light" ||
      GetDisplay()->GetTheme()->name() == "Light") {
    lv_obj_set_style_bg_color(toast_cont, lv_color_white(), 0);
    lv_obj_set_style_text_color(toast_label, text_color, 0);
  } else {
    lv_obj_set_style_bg_color(toast_cont, lv_color_black(), 0);
    lv_obj_set_style_text_color(toast_label, text_color, 0);
  }

  auto font = LvglThemeManager::GetInstance()
                  .GetTheme(GetDisplay()->GetTheme()->name())
                  ->text_font()
                  ->font();
  auto bg_color = LvglThemeManager::GetInstance()
                      .GetTheme(GetDisplay()->GetTheme()->name())
                      ->background_color();
  lv_obj_set_style_text_font(toast_label, font, 0);
  lv_obj_set_style_bg_color(toast_cont, bg_color, 0);

  if (toast_timer_ != nullptr && timeout_ms > 0) {
    ESP_LOGI(TAG, "________________ToastOpen timer started, timeout=%d",
             timeout_ms);
    esp_timer_start_once(toast_timer_, timeout_ms * 1000);
  }
}

void Mz95V1Board::ToastForceClose() {
  if (display_ == nullptr) {
    return;
  }

  if (toast_cont != NULL && toast_label != NULL) {
    lv_obj_delete(toast_cont);
    toast_cont = NULL;
    toast_label = NULL;
  }

  if (toast_timer_ != nullptr) {
    esp_timer_stop(toast_timer_);
  }
}
