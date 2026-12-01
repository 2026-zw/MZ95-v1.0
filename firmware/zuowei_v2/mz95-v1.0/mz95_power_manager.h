#pragma once

#include <cstdint>
#include <functional>

#include <driver/gpio.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_timer.h>

// MZ95 电源管理（电池电压 / 外部电源 / 低压保护）
//
// ==== 硬件依据（doc/MZ95-_V1.0.pdf 的「充电」页）====
//  1) 外部电源检测：VBUS --R6(1K)--> DC/IN(GPIO16/XTAL_32K_N) --R7(2K)--> GND
//     插入 DC/USB 时约 3.3V，就是个普通数字输入。
//  2) 电池电压采样：VCC(电池) --R19(5.1K)--> VBAT_DET(GPIO8) --R20(10K)--> GND
//     VBAT_DET 上还有 C30(104) 滤波到 GND；GPIO8 = ADC1_CH7。
//     分压比 = 10K/(5.1K+10K) = 0.6623，满电 4.2V 时引脚上 2.78V（12dB 量程内，不饱和）。
//  3) 充电 IC = LGS4056HDA-4.35（恒压 4.35V）。它的 CHRG/DONE 只接到独立的电源
//     MCU(CA51M550S1A)，ESP32 侧没有充电状态脚，所以固件用「DC_IN 是否插入」
//     作为「外接电源/正在充电」的判据（插着 DC 且电压在上升即为充电）。
//
// ==== 职责 ====
//  1) 1Hz 采样电池电压（8 点滑动平均 + ADC 曲线校准），每 N 秒（默认 10s）打一条电量日志
//  2) 对外提供：电量百分比 / 电池 mV / 是否插着外接电源 / 是否已采到有效样本
//  3) 低压保护：电池供电且电压持续低于阈值时回调（板级接到整机断电）
class Mz95PowerManager {
 public:
  struct Status {
    int raw = 0;                  // ADC 原始值(12bit)
    int pin_mv = 0;               // VBAT_DET 引脚电压
    int battery_mv = 0;           // 折算出的电池电压（滑动平均后的值）
    int instant_battery_mv = 0;   // 本次瞬时折算值（未平均）
    uint8_t level = 1;            // 1..100（有效电量最低显示 1%，最低不是 0%）
    int samples = 0;              // 已累积的样本数
    bool external_power = false;  // 是否插着 DC/USB
    bool valid = false;           // 电压是否落在可信区间
  };

  using ShutdownCallback = std::function<void()>;
  using StatusChangeCallback =
      std::function<void(int percent, bool external_power)>;
  // 每次 1Hz 采样后都会回调，供板级做电量百分比阈值判断（如低电量关机）。
  using BatterySampleCallback = std::function<void(const Status &status)>;

  // dc_in_pin：外部电源检测脚；vbat_channel：电池分压所在的 ADC 通道；
  // divider_upper/lower_kohm：分压上/下电阻（R19/R20）
  Mz95PowerManager(gpio_num_t dc_in_pin, adc_channel_t vbat_channel,
                   float divider_upper_kohm, float divider_lower_kohm,
                   int full_charge_mv);
  ~Mz95PowerManager();

  // 配置 IO/ADC/1Hz 定时器。返回 false 表示 ADC 起不来（仍可用 DC_IN 判断电源）
  bool Init();

  // 电量日志周期（秒），需在 Init() 之前调用
  void SetLogIntervalSeconds(int seconds);

  bool IsExternalPower() const;                 // 实时电平，不缓存
  bool IsCharging() const { return IsExternalPower(); }
  bool IsDischarging() const { return !IsExternalPower(); }
  uint8_t GetLevel() const { return status_.level; }
  int GetBatteryMv() const { return status_.battery_mv; }
  bool HasSample() const { return voltage_count_ > 0; }
  const Status &status() const { return status_; }

  // 低压保护：连续 low_seconds 秒低于 threshold_mv 且处于电池供电时触发
  void EnableLowVoltageShutdown(int threshold_mv, int low_seconds);
  void OnLowVoltageShutdown(ShutdownCallback cb) {
    on_low_voltage_shutdown_ = std::move(cb);
  }

  // 注册外部电源和估算满电状态变化回调，回调运行在电源采样定时器任务中。
  void OnStatusChange(StatusChangeCallback cb) {
    on_status_change_ = std::move(cb);
  }
  // 注册每次采样回调（1Hz），回调运行在电源采样定时器任务中。
  void OnBatterySample(BatterySampleCallback cb) {
    on_battery_sample_ = std::move(cb);
  }
  // 立刻采一次并打日志（开机自检用）
  void LogOnce(const char *reason);

 private:
  static constexpr int kAverageCount = 8;   // 8 点滑动平均 ≈ 8 秒
  // 电压可信区间：低于 2.0V 基本可判定为「没接电池 / 分压电阻没焊 / 采样走线断」，
  // 此时绝不能触发低压保护，否则会把正常机器误关。
  static constexpr int kMinPlausibleMv = 2000;
  static constexpr int kMaxPlausibleMv = 4600;

  void Tick();   // 1Hz
  bool Sample(); // 采一次并更新 status_
  uint8_t VoltageToLevel(int battery_mv) const;
  // 充电满电判定：连续 5 分钟电量增长 <= 3% 视为充满，并重新标定
  // “ADC 电压 -> 百分比”曲线的满电锚点。
  void UpdateFullChargeDetection();
  void CalibrateFullCharge(int measured_mv);

  gpio_num_t dc_in_pin_;
  adc_channel_t vbat_channel_;
  float divider_upper_kohm_;
  float divider_lower_kohm_;
  int full_charge_mv_;

  adc_oneshot_unit_handle_t adc_handle_ = nullptr;
  adc_cali_handle_t cali_handle_ = nullptr;
  bool cali_enabled_ = false;
  esp_timer_handle_t timer_handle_ = nullptr;

  Status status_;
  int voltage_values_[kAverageCount] = {};
  // 逐样本做充电压升补偿后的电压，单独一个平均窗口用于显示电量。
  int level_values_[kAverageCount] = {};
  int voltage_count_ = 0;
  int voltage_index_ = 0;
  int ticks_ = 0;
  int log_interval_ticks_ = 10;

  bool low_voltage_protect_enabled_ = false;
  int low_voltage_threshold_mv_ = 3300;
  int low_voltage_seconds_ = 10;
  int low_voltage_ticks_ = 0;
  bool shutdown_fired_ = false;

  // 满电判定窗口
  bool charge_window_valid_ = false;
  int charge_window_start_level_ = 100;
  int charge_window_ticks_ = 0;
  bool full_charge_detected_ = false;
  ShutdownCallback on_low_voltage_shutdown_;
  StatusChangeCallback on_status_change_;
  BatterySampleCallback on_battery_sample_;
  bool power_state_initialized_ = false;
  bool full_status_notified_ = false;
};
