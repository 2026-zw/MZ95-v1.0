#ifndef MZ_SERVO_H
#define MZ_SERVO_H

#include "driver/gpio.h"
#include "driver/mcpwm_prelude.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Servo configuration structure.
 */
typedef struct {
    gpio_num_t gpio_num;        /**< GPIO number for servo signal */
    int group_id;               /**< MCPWM group ID (0 or 1) */
    float max_angle;            /**< Maximum angle (default 180) */
    float min_width_us;         /**< Minimum pulse width in microseconds (default 500) */
    float max_width_us;         /**< Maximum pulse width in microseconds (default 2500) */
} mz_servo_config_t;

/**
 * @brief Opaque servo handle.
 */
typedef struct mz_servo_dev *mz_servo_handle_t;

/**
 * @brief Initialize multiple servos.
 *
 * @param configs   Array of servo configurations.
 * @param count     Number of servos to initialize (max 6, 3 per MCPWM group).
 * @param freq      PWM frequency in Hz (typically 50).
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t mz_servo_init(const mz_servo_config_t *configs, uint8_t count, uint32_t freq);

/**
 * @brief Set servo angle.
 *
 * @param handle Servo handle returned by mz_servo_init (via index).
 * @param angle  Target angle in degrees (0 ~ max_angle).
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t mz_servo_set_angle(mz_servo_handle_t handle, float angle);

/**
 * @brief Get current servo angle.
 *
 * @param handle Servo handle.
 * @return Current angle in degrees.
 */
float mz_servo_get_angle(mz_servo_handle_t handle);

/**
 * @brief Get servo handle by index (0-based, matching init order).
 *
 * @param index Index of servo (0 to count-1).
 * @return Servo handle, or NULL if invalid.
 */
mz_servo_handle_t mz_servo_get_handle(uint8_t index);

/**
 * @brief Deinitialize all servos and release resources.
 *
 * @return ESP_OK on success, error code otherwise.
 */
esp_err_t mz_servo_deinit(void);

/**
 * @brief Set raw pulse width in microseconds (for calibration).
 *
 * @param handle   Servo handle.
 * @param pulse_us Pulse width in microseconds.
 * @return ESP_OK on success.
 */
esp_err_t mz_servo_set_pulse_width(mz_servo_handle_t handle, uint32_t pulse_us);

/**
 * @brief Update calibration parameters at runtime.
 *
 * @param handle    Servo handle.
 * @param min_us    New minimum pulse width (us).
 * @param max_us    New maximum pulse width (us).
 * @param max_angle New maximum angle (degrees).
 * @return ESP_OK on success.
 */
esp_err_t mz_servo_set_cal(mz_servo_handle_t handle, float min_us, float max_us, float max_angle);

/**
 * @brief Get calibration parameters.
 *
 * @param handle    Servo handle.
 * @param min_us    Output: current minimum pulse width.
 * @param max_us    Output: current maximum pulse width.
 * @param max_angle Output: current maximum angle.
 * @return ESP_OK on success.
 */
esp_err_t mz_servo_get_cal(mz_servo_handle_t handle, float *min_us, float *max_us, float *max_angle);

#ifdef __cplusplus
}
#endif

#endif /* MZ_SERVO_H */
