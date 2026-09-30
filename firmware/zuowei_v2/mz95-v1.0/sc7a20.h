#ifndef SC7A20_H
#define SC7A20_H

#include <driver/i2c_master.h>
#include <esp_err.h>
#include <stdint.h>

// SC7A20 三轴加速度计驱动
//
// 一比一复刻同厂已跑通 SC7A20 的那份实现（接口、寄存器、流程、符号还原都照抄）：
//   D:\mz83-klxj-s3\main\boards\common\sc7a20.h / sc7a20.cc
// 使用它的板子：firmware\zuowei_v2\mz73-s3-sm / mz83-klxj-s3 / mz88-xn-s3
//   （mz88 的注释里记了真机调试细节，可确认那颗芯片是真的读出过数据的）
class Sc7a20 {
 public:
  Sc7a20(i2c_master_bus_handle_t i2c_bus, uint8_t addr = 0x18);
  ~Sc7a20();

  bool Initialize();
  bool ReadAcceleration(float &x, float &y, float &z);

 private:
  bool WriteReg(uint8_t reg, uint8_t value);
  bool ReadReg(uint8_t reg, uint8_t &value);
  bool ReadRegs(uint8_t reg, uint8_t *buf, size_t len);
  static int16_t Complement12Bit(uint8_t msb, uint8_t lsb);

  i2c_master_dev_handle_t dev_ = nullptr;
};

#endif
