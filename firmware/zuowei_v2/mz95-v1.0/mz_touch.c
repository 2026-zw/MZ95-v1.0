#include "mz_touch.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Protocol: bit 1 = 3ms HIGH + 1ms LOW, bit 0 = 1ms HIGH + 3ms LOW
// Threshold at 2ms (midpoint) distinguishes the two.
#define BIT_THRESHOLD_US    2000
#define FRAME_BITS          3
#define RELEASE_TIMEOUT_MS  100

static const char *TAG = "mz_touch";

static gpio_num_t s_gpio;
static mz_touch_cb_t s_callback;

static volatile int64_t s_rise_time_us;
static volatile int s_bit_index;
static volatile uint8_t s_frame_bits;
static volatile uint8_t s_key_state;

static TaskHandle_t s_task;

static void IRAM_ATTR gpio_isr(void *arg)
{
    int64_t now = esp_timer_get_time();
    int level = gpio_get_level(s_gpio);

    if (level == 1) {
        s_rise_time_us = now;
        return;
    }

    if (s_bit_index >= FRAME_BITS) {
        return;
    }

    int64_t high_us = now - s_rise_time_us;
    if (high_us > BIT_THRESHOLD_US) {
        s_frame_bits |= (1 << s_bit_index);
    }
    s_bit_index++;

    if (s_bit_index >= FRAME_BITS) {
        s_key_state = s_frame_bits;
        s_bit_index = 0;
        s_frame_bits = 0;
        BaseType_t woke = pdFALSE;
        xTaskNotifyFromISR(s_task, s_key_state, eSetValueWithOverwrite, &woke);
        portYIELD_FROM_ISR(woke);
    }
}

static void touch_task(void *arg)
{
    uint32_t val;
    for (;;) {
        if (xTaskNotifyWait(0, UINT32_MAX, &val, pdMS_TO_TICKS(RELEASE_TIMEOUT_MS))) {
            if (s_callback) {
                s_callback((uint8_t)val);
            }
        } else if (s_key_state != 0) {
            s_key_state = 0;
            if (s_callback) {
                s_callback(0);
            }
        }
    }
}

void mz_touch_init(gpio_num_t gpio, mz_touch_cb_t callback)
{
    s_gpio = gpio;
    s_callback = callback;

    xTaskCreate(touch_task, "mz_touch", MZ_TOUCH_TASK_STACK, NULL,
                MZ_TOUCH_TASK_PRIO, &s_task);

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << gpio),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    gpio_config(&io_conf);

    gpio_install_isr_service(0);
    gpio_isr_handler_add(gpio, gpio_isr, NULL);

    ESP_LOGI(TAG, "initialized on GPIO %d", gpio);
}

uint8_t mz_touch_get_state(void)
{
    return s_key_state;
}
