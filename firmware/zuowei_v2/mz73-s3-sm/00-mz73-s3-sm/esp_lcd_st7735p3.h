/*
 * SPDX-FileCopyrightText: 2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief ESP LCD: ST7735P3 (SPI interface)
 */
#pragma once

#include "esp_lcd_panel_vendor.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief LCD panel initialization commands.
 */
typedef struct {
    int cmd;                /*<! The specific LCD command */
    const void *data;       /*<! Buffer that holds the command specific data */
    size_t data_bytes;      /*<! Size of `data` in memory, in bytes */
    unsigned int delay_ms;  /*<! Delay in milliseconds after this command */
} st7735p3_lcd_init_cmd_t;

/**
 * @brief LCD panel vendor configuration.
 *
 * @note  Pass to `vendor_config` in `esp_lcd_panel_dev_config_t`.
 */
typedef struct {
    const st7735p3_lcd_init_cmd_t *init_cmds; /*!< Pointer to init commands array */
    uint16_t init_cmds_size;                  /*<! Number of commands in array */
} st7735p3_vendor_config_t;

/**
 * @brief Create LCD panel for model ST7735P3
 *
 * @param[in]  io               LCD panel IO handle
 * @param[in]  panel_dev_config  General panel device configuration
 * @param[out] ret_panel         Returned LCD panel handle
 * @return
 *          - ESP_ERR_INVALID_ARG if parameter is invalid
 *          - ESP_ERR_NO_MEM      if out of memory
 *          - ESP_OK              on success
 */
esp_err_t esp_lcd_new_panel_st7735p3(const esp_lcd_panel_io_handle_t io,
                                     const esp_lcd_panel_dev_config_t *panel_dev_config,
                                     esp_lcd_panel_handle_t *ret_panel);

#ifdef __cplusplus
}
#endif
