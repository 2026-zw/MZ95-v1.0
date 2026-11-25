#ifndef GEAR_MOTOR_H
#define GEAR_MOTOR_H

#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 齿轮马达驱动板 - 专用接口脉冲协议（GPIO14接专用接口信号脚）：
 *   位编码: 1=高1.5ms+低0.5ms, 0=高0.5ms+低1.5ms
 *   状态码(MSB先发): 10=正转 01=反转 00/11=停止
 *   开机: 拉高>100ms（init时自动开机）
 *   切换: 拉低2ms → 2位数据 → 拉高>100ms维持
 */

void gear_motor_init(gpio_num_t gpio);   /* 配置GPIO并开机(拉高500ms) */
void gear_motor_power_on(void);          /* 单独开机 */
void gear_motor_idle(void);              /* 拉低释放驱动板(让按钮能关机) */
void gear_motor_forward(void);           /* 正转 10 (MSB) */
void gear_motor_reverse(void);           /* 反转 01 (MSB) */
void gear_motor_stop(void);              /* 停止 00 (MSB) */
void gear_motor_test_cmd(uint8_t cmd, int msb_first);  /* 穷举测试 */

#ifdef __cplusplus
}
#endif

#endif /* GEAR_MOTOR_H */
