#include "mz_servo.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "mz_servo";

#define SERVO_CHECK(a, str, ret_val) \
    if (!(a)) { \
        ESP_LOGE(TAG, "%s(%d): %s", __FUNCTION__, __LINE__, str); \
        return (ret_val); \
    }

#define SERVO_FREQ_MIN       50
#define SERVO_FREQ_MAX       400
#define SERVO_MAX_COUNT      6
#define SERVO_TIMEBASE_RESOLUTION_HZ 1000000  /* 1 MHz, 1 us per tick */

struct mz_servo_dev {
    gpio_num_t gpio_num;
    int group_id;
    float max_angle;
    float min_width_us;
    float max_width_us;
    float current_angle;
    uint32_t freq;
    bool in_use;
    mcpwm_oper_handle_t oper;
    mcpwm_cmpr_handle_t cmpr;
    mcpwm_gen_handle_t gen;
};

static struct mz_servo_dev s_servos[SERVO_MAX_COUNT];
static uint8_t s_servo_count = 0;
static bool s_initialized = false;
static mcpwm_timer_handle_t s_timers[2] = {NULL, NULL};

static uint32_t angle_to_compare(const struct mz_servo_dev *dev, float angle)
{
    float pulse_us = angle / dev->max_angle
                     * (dev->max_width_us - dev->min_width_us)
                     + dev->min_width_us;
    return (uint32_t)pulse_us;
}

static esp_err_t ensure_timer(int group_id, uint32_t freq)
{
    if (s_timers[group_id] != NULL) {
        return ESP_OK;
    }

    uint32_t period_ticks = SERVO_TIMEBASE_RESOLUTION_HZ / freq;

    mcpwm_timer_config_t timer_config = {
        .group_id = group_id,
        .clk_src = MCPWM_TIMER_CLK_SRC_DEFAULT,
        .resolution_hz = SERVO_TIMEBASE_RESOLUTION_HZ,
        .period_ticks = period_ticks,
        .count_mode = MCPWM_TIMER_COUNT_MODE_UP,
    };
    esp_err_t ret = mcpwm_new_timer(&timer_config, &s_timers[group_id]);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "MCPWM timer config failed for group %d", group_id);
        return ret;
    }

    ret = mcpwm_timer_enable(s_timers[group_id]);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "MCPWM timer enable failed for group %d", group_id);
        return ret;
    }

    ret = mcpwm_timer_start_stop(s_timers[group_id], MCPWM_TIMER_START_NO_STOP);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "MCPWM timer start failed for group %d", group_id);
        return ret;
    }

    ESP_LOGI(TAG, "MCPWM timer created for group %d, freq=%lu Hz", group_id, (unsigned long)freq);
    return ESP_OK;
}

esp_err_t mz_servo_init(const mz_servo_config_t *configs, uint8_t count, uint32_t freq)
{
    SERVO_CHECK(configs != NULL, "configs is NULL", ESP_ERR_INVALID_ARG);
    SERVO_CHECK(count > 0 && count <= SERVO_MAX_COUNT,
                "servo count out of range (1-6)", ESP_ERR_INVALID_ARG);
    SERVO_CHECK(freq >= SERVO_FREQ_MIN && freq <= SERVO_FREQ_MAX,
                "frequency out of range (50-400 Hz)", ESP_ERR_INVALID_ARG);
    SERVO_CHECK(!s_initialized, "servos already initialized", ESP_ERR_INVALID_STATE);

    for (uint8_t i = 0; i < count; i++) {
        SERVO_CHECK(GPIO_IS_VALID_OUTPUT_GPIO(configs[i].gpio_num),
                    "invalid GPIO for servo output", ESP_ERR_INVALID_ARG);
        SERVO_CHECK(configs[i].group_id >= 0 && configs[i].group_id <= 1,
                    "group_id must be 0 or 1", ESP_ERR_INVALID_ARG);
    }

    memset(s_servos, 0, sizeof(s_servos));

    uint8_t i;
    for (i = 0; i < count; i++) {
        int gid = configs[i].group_id;

        esp_err_t ret = ensure_timer(gid, freq);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "%s(%d): timer init failed", __FUNCTION__, __LINE__);
            goto fail;
        }

        mcpwm_operator_config_t oper_config = {
            .group_id = gid,
        };
        ret = mcpwm_new_operator(&oper_config, &s_servos[i].oper);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "MCPWM operator create failed for servo %d", i);
            goto fail;
        }

        ret = mcpwm_operator_connect_timer(s_servos[i].oper, s_timers[gid]);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "MCPWM operator-timer connect failed for servo %d", i);
            goto fail;
        }

        mcpwm_comparator_config_t cmpr_config = {
            .flags.update_cmp_on_tez = true,
        };
        ret = mcpwm_new_comparator(s_servos[i].oper, &cmpr_config, &s_servos[i].cmpr);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "MCPWM comparator create failed for servo %d", i);
            goto fail;
        }

        mcpwm_generator_config_t gen_config = {
            .gen_gpio_num = configs[i].gpio_num,
        };
        ret = mcpwm_new_generator(s_servos[i].oper, &gen_config, &s_servos[i].gen);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "MCPWM generator create failed for servo %d", i);
            goto fail;
        }

        mcpwm_generator_set_action_on_timer_event(s_servos[i].gen,
            MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH));
        mcpwm_generator_set_action_on_compare_event(s_servos[i].gen,
            MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, s_servos[i].cmpr, MCPWM_GEN_ACTION_LOW));

        s_servos[i].gpio_num = configs[i].gpio_num;
        s_servos[i].group_id = gid;
        s_servos[i].max_angle = configs[i].max_angle > 0 ? configs[i].max_angle : 180.0f;
        s_servos[i].min_width_us = configs[i].min_width_us > 0 ? configs[i].min_width_us : 500.0f;
        s_servos[i].max_width_us = configs[i].max_width_us > 0 ? configs[i].max_width_us : 2500.0f;
        s_servos[i].freq = freq;
        s_servos[i].current_angle = 0.0f;
        s_servos[i].in_use = true;

        mcpwm_comparator_set_compare_value(s_servos[i].cmpr, angle_to_compare(&s_servos[i], 0.0f));

        ESP_LOGI(TAG, "Servo %d: GPIO=%d, group=%d, initialized at 0 deg",
                 i, configs[i].gpio_num, gid);
    }

    s_servo_count = count;
    s_initialized = true;
    return ESP_OK;

fail:
    for (uint8_t j = 0; j <= i; j++) {
        if (s_servos[j].gen) {
            mcpwm_del_generator(s_servos[j].gen);
            s_servos[j].gen = NULL;
        }
        if (s_servos[j].cmpr) {
            mcpwm_del_comparator(s_servos[j].cmpr);
            s_servos[j].cmpr = NULL;
        }
        if (s_servos[j].oper) {
            mcpwm_del_operator(s_servos[j].oper);
            s_servos[j].oper = NULL;
        }
    }
    return ESP_FAIL;
}

esp_err_t mz_servo_set_angle(mz_servo_handle_t handle, float angle)
{
    SERVO_CHECK(handle != NULL, "handle is NULL", ESP_ERR_INVALID_ARG);
    SERVO_CHECK(s_initialized, "servos not initialized", ESP_ERR_INVALID_STATE);
    SERVO_CHECK(angle >= 0.0f && angle <= handle->max_angle,
                "angle out of range", ESP_ERR_INVALID_ARG);

    uint32_t cmp = angle_to_compare(handle, angle);
    esp_err_t ret = mcpwm_comparator_set_compare_value(handle->cmpr, cmp);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "mcpwm_comparator_set_compare_value failed");
        return ESP_FAIL;
    }

    handle->current_angle = angle;
    return ESP_OK;
}

float mz_servo_get_angle(mz_servo_handle_t handle)
{
    if (handle == NULL || !s_initialized) {
        return -1.0f;
    }
    return handle->current_angle;
}

mz_servo_handle_t mz_servo_get_handle(uint8_t index)
{
    if (index >= s_servo_count || !s_initialized) {
        return NULL;
    }
    return &s_servos[index];
}

esp_err_t mz_servo_set_pulse_width(mz_servo_handle_t handle, uint32_t pulse_us)
{
    SERVO_CHECK(handle != NULL, "handle is NULL", ESP_ERR_INVALID_ARG);
    SERVO_CHECK(s_initialized, "servos not initialized", ESP_ERR_INVALID_STATE);

    esp_err_t ret = mcpwm_comparator_set_compare_value(handle->cmpr, pulse_us);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "mcpwm_comparator_set_compare_value failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t mz_servo_set_cal(mz_servo_handle_t handle, float min_us, float max_us, float max_angle)
{
    SERVO_CHECK(handle != NULL, "handle is NULL", ESP_ERR_INVALID_ARG);
    SERVO_CHECK(min_us > 0 && max_us > min_us, "invalid pulse width range", ESP_ERR_INVALID_ARG);
    SERVO_CHECK(max_angle > 0, "max_angle must be positive", ESP_ERR_INVALID_ARG);
    handle->min_width_us = min_us;
    handle->max_width_us = max_us;
    handle->max_angle = max_angle;
    return ESP_OK;
}

esp_err_t mz_servo_get_cal(mz_servo_handle_t handle, float *min_us, float *max_us, float *max_angle)
{
    SERVO_CHECK(handle != NULL, "handle is NULL", ESP_ERR_INVALID_ARG);
    if (min_us) *min_us = handle->min_width_us;
    if (max_us) *max_us = handle->max_width_us;
    if (max_angle) *max_angle = handle->max_angle;
    return ESP_OK;
}

esp_err_t mz_servo_deinit(void)
{
    SERVO_CHECK(s_initialized, "servos not initialized", ESP_ERR_INVALID_STATE);

    for (uint8_t i = 0; i < s_servo_count; i++) {
        if (s_servos[i].in_use) {
            if (s_servos[i].gen) mcpwm_del_generator(s_servos[i].gen);
            if (s_servos[i].cmpr) mcpwm_del_comparator(s_servos[i].cmpr);
            if (s_servos[i].oper) mcpwm_del_operator(s_servos[i].oper);
            s_servos[i].gen = NULL;
            s_servos[i].cmpr = NULL;
            s_servos[i].oper = NULL;
            s_servos[i].in_use = false;
        }
    }

    for (int g = 0; g < 2; g++) {
        if (s_timers[g]) {
            mcpwm_timer_start_stop(s_timers[g], MCPWM_TIMER_STOP_EMPTY);
            mcpwm_timer_disable(s_timers[g]);
            mcpwm_del_timer(s_timers[g]);
            s_timers[g] = NULL;
        }
    }

    s_servo_count = 0;
    s_initialized = false;
    ESP_LOGI(TAG, "All servos deinitialized");
    return ESP_OK;
}
