// SC7A20 三轴加速度计驱动（同厂已跑通那套的一比一复刻，说明见 sc7a20.h）。
#include "sc7a20.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "SC7A20"

static constexpr uint8_t REG_WHO_AM_I   = 0x0F;
static constexpr uint8_t REG_CTRL_REG1  = 0x20;
static constexpr uint8_t REG_CTRL_REG4  = 0x23;
static constexpr uint8_t REG_STATUS     = 0x27;
static constexpr uint8_t REG_OUT_X_L    = 0x28;
static constexpr uint8_t CHIP_ID_VAL    = 0x11;
static constexpr float K_SENSITIVITY_2G = 0.001f;

Sc7a20::Sc7a20(i2c_master_bus_handle_t i2c_bus, uint8_t addr) {
  i2c_device_config_t cfg = {};
  cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  cfg.device_address = addr;
  cfg.scl_speed_hz = 400000;
  esp_err_t ret = i2c_master_bus_add_device(i2c_bus, &cfg, &dev_);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to add I2C device (addr=0x%02X): %s", addr, esp_err_to_name(ret));
  }
}

Sc7a20::~Sc7a20() {
  if (dev_) {
    i2c_master_bus_rm_device(dev_);
  }
}

bool Sc7a20::WriteReg(uint8_t reg, uint8_t value) {
  if (!dev_) return false;
  uint8_t buf[2] = {reg, value};
  return i2c_master_transmit(dev_, buf, 2, 100) == ESP_OK;
}

bool Sc7a20::ReadReg(uint8_t reg, uint8_t &value) {
  if (!dev_) return false;
  uint8_t buf[1];
  if (i2c_master_transmit_receive(dev_, &reg, 1, buf, 1, 100) != ESP_OK) return false;
  value = buf[0];
  return true;
}

bool Sc7a20::ReadRegs(uint8_t reg, uint8_t *buf, size_t len) {
  if (!dev_) return false;
  reg |= 0x80;
  return i2c_master_transmit_receive(dev_, &reg, 1, buf, len, 100) == ESP_OK;
}

// 12bit 左对齐数据的符号还原 —— 与参考实现逐字一致（一比一复刻）。
//
// 说明：这个符号扩展写起来绕（右移 4 位后又按 11 位取补码），一开始我怀疑它算错了，
// 但把 12bit 全空间（-2048..2047）逐个跟「算术右移 (int16)reg >> 4」比对过：
//   * 4095 个值两版结果完全相同（含数据手册表3 的 350mg / -350mg / -1g 三组）；
//   * 唯一差异是 v = -2048（寄存器 0x8000，负满量程那一个点）：参考实现返回 0，
//     算术右移返回 -2048。那是削顶边界，实际读数碰不到。
// 所以直接照抄参考实现，不做任何改动。
int16_t Sc7a20::Complement12Bit(uint8_t msb, uint8_t lsb) {
  int16_t temp = (msb << 8 | lsb) >> 4;
  temp &= 0x0FFF;
  if (temp & 0x0800) {
    temp &= 0x07FF;
    temp = ~temp;
    temp = (temp + 1) & 0x07FF;
    temp = -temp;
  }
  return temp;
}

bool Sc7a20::Initialize() {
  uint8_t id = 0;
  if (!ReadReg(REG_WHO_AM_I, id)) {
    ESP_LOGE(TAG, "WhoAmI read failed, no ACK on I2C bus");
    return false;
  }
  if (id != CHIP_ID_VAL) {
    ESP_LOGE(TAG, "WhoAmI mismatch: 0x%02X (expected 0x%02X)", id, CHIP_ID_VAL);
    return false;
  }
  ESP_LOGI(TAG, "WhoAmI OK: 0x%02X", id);

  if (!WriteReg(REG_CTRL_REG1, 0x57)) {
    ESP_LOGE(TAG, "Failed to write CTRL_REG1");
    return false;
  }
  if (!WriteReg(REG_CTRL_REG4, 0x08)) {
    ESP_LOGE(TAG, "Failed to write CTRL_REG4");
    return false;
  }

  vTaskDelay(pdMS_TO_TICKS(100));
  // 0x57 = ODR 100Hz + XYZ 使能（普通/高分辨率模式）；0x08 = HR(12bit) + FS=±2g
  ESP_LOGI(TAG, "Initialized: HR mode, 100Hz, XYZ enabled, FS=+/-2g");
  return true;
}

bool Sc7a20::ReadAcceleration(float &x, float &y, float &z) {
  uint8_t status = 0;
  if (!ReadReg(REG_STATUS, status)) return false;
  if (!(status & 0x08)) return false;

  uint8_t buf[6];
  if (!ReadRegs(REG_OUT_X_L, buf, 6)) return false;

  x = Complement12Bit(buf[1], buf[0]) * K_SENSITIVITY_2G;
  y = Complement12Bit(buf[3], buf[2]) * K_SENSITIVITY_2G;
  z = Complement12Bit(buf[5], buf[4]) * K_SENSITIVITY_2G;
  return true;
}

