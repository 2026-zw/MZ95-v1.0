#include "mz95_power_manager.h"

#include <algorithm>
#include <cstdio>

#include <esp_log.h>

#include "settings.h"

#undef TAG
#define TAG "Mz95Power"

namespace {

// 充电满电判定：5 分钟内电量增长不超过 3% 视为充满。
constexpr int kFullChargeWindowTicks = 5 * 60;  // 1Hz 采样
constexpr int kFullChargeMaxDeltaPercent = 3;
// 防止把充电异常/电压采样异常误判成“已充满”：平台电压必须接近满充电压。
// 满充 4.35V 留 100mV 余量 -> 只有 >=4.25V 才允许标定；3.95V(半满)再也标不了。
constexpr int kFullChargeMinMvBelowFull = 100;
constexpr const char *kFullChargeNvsNamespace = "battery";
// 换新 key（full_mv -> full_mv2）：旧固件把锚点标低到 3.95V 也写在这个命名空间里，
// 换名后新固件不再读取旧值，存量设备升级后自动回到 menuconfig 的 4.35V。
constexpr const char *kFullChargeNvsKey = "full_mv2";

// 电量曲线：以「满充电压的千分比 → 电量%」表示，按 4.2V 电芯标定：
//   714‰=3.00V→0%  845‰=3.55V→20%  881‰=3.70V→40%
//   917‰=3.85V→60% 952‰=4.00V→80%  1000‰=4.20V→100%
// 换成 4.35V 电芯时整条曲线等比上移，不需要改代码。
constexpr int kCurvePermille[] = {714, 845, 881, 917, 952, 1000};
constexpr int kCurvePercent[] = {0, 20, 40, 60, 80, 100};
constexpr int kCurvePoints = sizeof(kCurvePercent) / sizeof(kCurvePercent[0]);

// 插上充电线后充电电流会把端电压抬高（实测约 50mV）。计算显示电量时减掉，
// 避免插线瞬间百分比跳变；原始电压仍用于日志和满电标定。
constexpr int kChargingMvCompensation = 50;

}  // namespace

Mz95PowerManager::Mz95PowerManager(gpio_num_t dc_in_pin, adc_channel_t vbat_channel,
                                   float divider_upper_kohm, float divider_lower_kohm,
                                   int full_charge_mv)
    : dc_in_pin_(dc_in_pin),
      vbat_channel_(vbat_channel),
      divider_upper_kohm_(divider_upper_kohm),
      divider_lower_kohm_(divider_lower_kohm),
      full_charge_mv_(full_charge_mv) {}

Mz95PowerManager::~Mz95PowerManager() {
  if (timer_handle_ != nullptr) {
    esp_timer_stop(timer_handle_);
    esp_timer_delete(timer_handle_);
  }
  if (adc_handle_ != nullptr) {
    adc_oneshot_del_unit(adc_handle_);
  }
  if (cali_handle_ != nullptr) {
    adc_cali_delete_scheme_curve_fitting(cali_handle_);
  }
}

void Mz95PowerManager::SetLogIntervalSeconds(int seconds) {
  if (seconds >= 1) {
    log_interval_ticks_ = seconds;
  }
}

bool Mz95PowerManager::IsExternalPower() const {
  // 实时读电平，不用缓存值：拔插瞬间的判断不能有 1 秒的滞后
  return gpio_get_level(dc_in_pin_) == 1;
}

bool Mz95PowerManager::Init() {
  // 如果上次充电已经自动标定过满电电压，优先使用 NVS 里的值。
  bool full_mv_from_nvs = false;
  {
    Settings battery_settings(kFullChargeNvsNamespace, false);
    const int stored_full_mv =
        battery_settings.GetInt(kFullChargeNvsKey, 0);
    // 只接受接近满充的锚点（>=4.2V）；更低的旧值一律丢弃，避免升级后继续虚高。
    if (stored_full_mv >= 4200 && stored_full_mv <= kMaxPlausibleMv) {
      full_charge_mv_ = stored_full_mv;
      full_mv_from_nvs = true;
    }
  }

  // ---- 外部电源检测脚：外部已有 R6/R7 分压，片内不再上下拉 ----
  gpio_config_t dc_conf = {};
  dc_conf.pin_bit_mask = (1ULL << dc_in_pin_);
  dc_conf.mode = GPIO_MODE_INPUT;
  dc_conf.pull_up_en = GPIO_PULLUP_DISABLE;
  dc_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
  dc_conf.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&dc_conf);

  // ---- 电池电压 ADC ----
  bool adc_ready = true;
  adc_oneshot_unit_init_cfg_t unit_cfg = {};
  unit_cfg.unit_id = ADC_UNIT_1;
  unit_cfg.ulp_mode = ADC_ULP_MODE_DISABLE;
  if (adc_oneshot_new_unit(&unit_cfg, &adc_handle_) != ESP_OK) {
    ESP_LOGE(TAG, "adc_oneshot_new_unit failed, battery voltage disabled");
    adc_handle_ = nullptr;
    adc_ready = false;
  } else {
    adc_oneshot_chan_cfg_t chan_cfg = {};
    chan_cfg.atten = ADC_ATTEN_DB_12;
    chan_cfg.bitwidth = ADC_BITWIDTH_12;
    if (adc_oneshot_config_channel(adc_handle_, vbat_channel_, &chan_cfg) != ESP_OK) {
      ESP_LOGE(TAG, "adc config channel %d failed", static_cast<int>(vbat_channel_));
      adc_ready = false;
    }

    // 曲线校准把 raw 直接换成 mV，省掉手算斜率，也消除片间误差
    adc_cali_curve_fitting_config_t curve_cfg = {};
    curve_cfg.unit_id = ADC_UNIT_1;
    curve_cfg.chan = vbat_channel_;  // 部分芯片是逐通道校准，这里必须填对
    curve_cfg.atten = ADC_ATTEN_DB_12;
    curve_cfg.bitwidth = ADC_BITWIDTH_12;
    if (adc_cali_create_scheme_curve_fitting(&curve_cfg, &cali_handle_) == ESP_OK) {
      cali_enabled_ = true;
    } else {
      cali_handle_ = nullptr;
      ESP_LOGW(TAG, "ADC cali not available, fallback to raw*3100/4095");
    }
  }

  const float ratio = divider_lower_kohm_ / (divider_upper_kohm_ + divider_lower_kohm_);
  ESP_LOGI(TAG, "battery sense: VBAT_DET=ADC1_CH%d, divider %.1fK/%.1fK -> ratio %.4f, "
                "full=%dmV(%s), ext-power pin=GPIO%d",
           static_cast<int>(vbat_channel_), divider_upper_kohm_, divider_lower_kohm_, ratio,
           full_charge_mv_, full_mv_from_nvs ? "NVS calibrated" : "config", dc_in_pin_);
  ESP_LOGI(TAG, "power source at boot: %s (GPIO%d level=%d)",
           IsExternalPower() ? "DC/USB" : "battery", dc_in_pin_, gpio_get_level(dc_in_pin_));

  // ---- 1Hz 采样定时器 ----
  esp_timer_create_args_t timer_args = {};
  timer_args.callback = [](void *arg) { static_cast<Mz95PowerManager *>(arg)->Tick(); };
  timer_args.arg = this;
  timer_args.dispatch_method = ESP_TIMER_TASK;
  timer_args.name = "battery_check";
  timer_args.skip_unhandled_events = true;
  if (esp_timer_create(&timer_args, &timer_handle_) != ESP_OK) {
    ESP_LOGE(TAG, "esp_timer_create failed");
    return adc_ready;
  }
  esp_timer_start_periodic(timer_handle_, 1000 * 1000);

  return adc_ready;
}

void Mz95PowerManager::EnableLowVoltageShutdown(int threshold_mv, int low_seconds) {
  low_voltage_threshold_mv_ = threshold_mv;
  low_voltage_seconds_ = std::max(1, low_seconds);
  low_voltage_protect_enabled_ = true;
  ESP_LOGI(TAG, "low voltage protection: %dmV for %ds (battery only) -> power off",
           low_voltage_threshold_mv_, low_voltage_seconds_);
}

void Mz95PowerManager::Tick() {
  ticks_++;
  const bool previous_external_power =
      power_state_initialized_ && status_.external_power;
  const bool sampled = Sample();

  const bool external_power = IsExternalPower();
  const bool power_state_changed =
      !power_state_initialized_ || previous_external_power != external_power;
  status_.external_power = external_power;

  if (!external_power) {
    full_status_notified_ = false;
    // 拔掉外部电源后，下一次充电重新做满电判定。
    full_charge_detected_ = false;
    charge_window_valid_ = false;
  } else if (sampled && status_.valid) {
    UpdateFullChargeDetection();
  }

  if (on_status_change_ != nullptr) {
    if (power_state_changed) {
      on_status_change_(status_.level, external_power);
      if (external_power && status_.valid && status_.level >= 100) {
        full_status_notified_ = true;
      }
    } else if (external_power && status_.valid && status_.level >= 100 &&
               !full_status_notified_ && !power_state_changed) {
      full_status_notified_ = true;
      on_status_change_(100, true);
    }
  }
  power_state_initialized_ = true;

  // 每次采样都把最新状态交给板级（低电量告警/关机判断）。
  // 采样失败时不回调，避免用上一次的旧电压误判低电量。
  if (sampled && on_battery_sample_ != nullptr) {
    on_battery_sample_(status_);
  }

  const bool should_log = (ticks_ % log_interval_ticks_) == 0;
  if (should_log) {
    LogOnce("periodic");
  }

  // ---- 低压保护 ----
  if (!low_voltage_protect_enabled_ || shutdown_fired_) {
    return;
  }
  if (!status_.valid || IsExternalPower()) {
    // 插着外部电源时不判低压（充电会把电压抬起来）；采样无效时也不许关机
    low_voltage_ticks_ = 0;
    return;
  }
  if (status_.battery_mv > low_voltage_threshold_mv_) {
    if (low_voltage_ticks_ > 0) {
      ESP_LOGI(TAG, "battery recovered to %dmV, low voltage counter cleared",
               status_.battery_mv);
    }
    low_voltage_ticks_ = 0;
    return;
  }

  low_voltage_ticks_++;
  ESP_LOGW(TAG, "low battery %dmV (threshold %dmV): %d/%d s before power off",
           status_.battery_mv, low_voltage_threshold_mv_, low_voltage_ticks_,
           low_voltage_seconds_);
  if (low_voltage_ticks_ >= low_voltage_seconds_) {
    shutdown_fired_ = true;
    ESP_LOGE(TAG, "battery %dmV below %dmV for %ds, protecting cell -> power off now",
             status_.battery_mv, low_voltage_threshold_mv_, low_voltage_seconds_);
    if (on_low_voltage_shutdown_) {
      on_low_voltage_shutdown_();
    }
  }
}

void Mz95PowerManager::UpdateFullChargeDetection() {
  if (!status_.valid || !status_.external_power || full_charge_detected_) {
    return;
  }

  if (!charge_window_valid_) {
    charge_window_valid_ = true;
    charge_window_start_level_ = status_.level;
    charge_window_ticks_ = 0;
    return;
  }

  // 充电过程中电量不应该下降；采样回落时重新开始窗口，避免把
  // 电压抖动误判成 5 分钟无增长。
  if (status_.level < charge_window_start_level_) {
    charge_window_start_level_ = status_.level;
    charge_window_ticks_ = 0;
    return;
  }

  charge_window_ticks_++;
  if (charge_window_ticks_ < kFullChargeWindowTicks) {
    return;
  }

  const int delta_percent = status_.level - charge_window_start_level_;
  if (delta_percent > kFullChargeMaxDeltaPercent) {
    // 还在明显充电，从当前电量重新开一个 5 分钟窗口。
    charge_window_start_level_ = status_.level;
    charge_window_ticks_ = 0;
    return;
  }

  // 电量不增长必须发生在接近满充的电压平台上；否则多半是充电异常，
  // 不能直接把当前值标成 100%。
  const int min_full_mv =
      std::max(3800, full_charge_mv_ - kFullChargeMinMvBelowFull);
  if (status_.battery_mv < min_full_mv) {
    ESP_LOGW(TAG,
             "charge plateau at %dmV (%d%%) for 5 min, but below full window %dmV; "
             "not calibrating",
             status_.battery_mv, status_.level, min_full_mv);
    charge_window_start_level_ = status_.level;
    charge_window_ticks_ = 0;
    return;
  }

  ESP_LOGW(TAG,
           "battery full detected: +%d%% over 5 min, vbat=%dmV, level=%d%%",
           delta_percent, status_.battery_mv, status_.level);
  CalibrateFullCharge(status_.battery_mv);
  charge_window_valid_ = false;
}

void Mz95PowerManager::CalibrateFullCharge(int measured_mv) {
  if (measured_mv < 4200 || measured_mv > kMaxPlausibleMv) {
    return;
  }

  const int old_full_mv = full_charge_mv_;
  full_charge_mv_ = measured_mv;
  full_charge_detected_ = true;
  full_status_notified_ = false;
  // 当前 ADC 电压就是新的 100% 锚点。
  status_.level = 100;

  ESP_LOGW(TAG,
           "full-charge calibration: full voltage %dmV -> %dmV, "
           "battery displayed as 100%%",
           old_full_mv, full_charge_mv_);

  // 变化超过 5mV 才写 NVS，避免每次充电都磨损 flash。
  if (measured_mv > old_full_mv + 5 || measured_mv < old_full_mv - 5) {
    Settings battery_settings(kFullChargeNvsNamespace, true);
    battery_settings.SetInt(kFullChargeNvsKey, measured_mv);
    ESP_LOGI(TAG, "saved full-charge voltage %dmV to NVS", measured_mv);
  }
}

bool Mz95PowerManager::Sample() {
  if (adc_handle_ == nullptr) {
    return false;
  }

  int raw = 0;
  if (adc_oneshot_read(adc_handle_, vbat_channel_, &raw) != ESP_OK) {
    ESP_LOGW(TAG, "adc read failed");
    return false;
  }

  int pin_mv = 0;
  if (cali_enabled_) {
    if (adc_cali_raw_to_voltage(cali_handle_, raw, &pin_mv) != ESP_OK) {
      pin_mv = raw * 3100 / 4095;
    }
  } else {
    pin_mv = raw * 3100 / 4095;
  }

  if (raw >= 4095) {
    ESP_LOGW(TAG, "battery ADC saturated (raw=%d pin=%dmV): check R19/R20 divider", raw, pin_mv);
  }

  const int instant_mv =
      static_cast<int>(pin_mv * (divider_upper_kohm_ + divider_lower_kohm_) / divider_lower_kohm_);

  const bool external_power = IsExternalPower();

  // 原始电压用于日志/低压保护/满电标定；显示电量用「逐样本补偿后」的平均：
  // 每一帧先把充电压升减掉再进 8 点窗口，插拔瞬间补偿和平均严格同步，
  // 短插几秒再拔也不会出现"先涨后降"。
  const int level_instant_mv =
      instant_mv - (external_power ? kChargingMvCompensation : 0);
  voltage_values_[voltage_index_] = instant_mv;
  level_values_[voltage_index_] = level_instant_mv;
  voltage_index_ = (voltage_index_ + 1) % kAverageCount;
  if (voltage_count_ < kAverageCount) {
    voltage_count_++;
  }
  int sum = 0;
  int level_sum = 0;
  for (int i = 0; i < voltage_count_; i++) {
    sum += voltage_values_[i];
    level_sum += level_values_[i];
  }
  const int average_mv = sum / voltage_count_;
  const int level_average_mv = level_sum / voltage_count_;

  status_.raw = raw;
  status_.pin_mv = pin_mv;
  status_.instant_battery_mv = instant_mv;
  status_.battery_mv = average_mv;
  status_.samples = voltage_count_;
  status_.external_power = external_power;
  status_.valid = average_mv >= kMinPlausibleMv && average_mv <= kMaxPlausibleMv;
  // 有效电池读数的最低显示电量为 1%，不再出现 0%。
  status_.level = status_.valid ? VoltageToLevel(level_average_mv) : 1;
  // 已经判定充满后，只要仍接着外部电源就锁定显示 100%。
  if (status_.valid && status_.external_power && full_charge_detected_) {
    status_.level = 100;
  }
  return true;
}

uint8_t Mz95PowerManager::VoltageToLevel(int battery_mv) const {
  // 曲线锚点按满充电压等比缩放
  int anchor_mv[kCurvePoints] = {};
  for (int i = 0; i < kCurvePoints; i++) {
    anchor_mv[i] = full_charge_mv_ * kCurvePermille[i] / 1000;
  }

  if (battery_mv <= anchor_mv[0]) {
    return 1;  // 电池最低显示 1%，不显示 0%
  }
  if (battery_mv >= anchor_mv[kCurvePoints - 1]) {
    return 100;
  }
  for (int i = 0; i < kCurvePoints - 1; i++) {
    if (battery_mv >= anchor_mv[i] && battery_mv < anchor_mv[i + 1]) {
      const float ratio = static_cast<float>(battery_mv - anchor_mv[i]) /
                          static_cast<float>(anchor_mv[i + 1] - anchor_mv[i]);
      const int level = static_cast<int>(
          kCurvePercent[i] + ratio * (kCurvePercent[i + 1] - kCurvePercent[i]));
      return static_cast<uint8_t>(level < 1 ? 1 : level);
    }
  }
  return 1;
}

void Mz95PowerManager::LogOnce(const char *reason) {
  if (adc_handle_ == nullptr) {
    ESP_LOGI(TAG, "[%s] battery: no ADC, source=%s", reason,
             status_.external_power ? "DC/USB" : "battery");
    return;
  }
  // 先保证有一条真实数据（开机头几秒 status_ 还是空的）
  if (status_.samples == 0) {
    Sample();
  }

  const char *source = status_.external_power ? "DC/USB" : "battery";
  if (!status_.valid) {
    ESP_LOGW(TAG,
             "[%s] battery: raw=%d pin=%dmV vbat=%dmV INVALID (expect %d~%dmV) "
             "level=-- src=%s — 检查 R19/R20 分压与 VBAT_DET 走线",
             reason, status_.raw, status_.pin_mv, status_.battery_mv, kMinPlausibleMv,
             kMaxPlausibleMv, source);
    return;
  }

  ESP_LOGI(TAG, "[%s] battery: raw=%d pin=%dmV vbat=%dmV(avg of %d, now %dmV) level=%d%% "
                "full=%dmV src=%s%s",
           reason, status_.raw, status_.pin_mv, status_.battery_mv, status_.samples,
           status_.instant_battery_mv, status_.level, full_charge_mv_, source,
           status_.external_power ? " (charging/external power)" : " (discharging)");
}
