#pragma once

#include "driver/gpio.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MZ_TOUCH_KEY_NUM 3

#define MZ_TOUCH_TASK_STACK  3072
#define MZ_TOUCH_TASK_PRIO   5

typedef void (*mz_touch_cb_t)(uint8_t key_state);

void mz_touch_init(gpio_num_t gpio, mz_touch_cb_t callback);
uint8_t mz_touch_get_state(void);

#ifdef __cplusplus
}
#endif
