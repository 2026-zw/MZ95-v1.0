/*
 * SPDX-FileCopyrightText: 2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <sys/cdefs.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_commands.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_check.h"

#include "esp_lcd_st7735p3.h"

static const char *TAG = "st7735p3";

static esp_err_t panel_st7735p3_del(esp_lcd_panel_t *panel);
static esp_err_t panel_st7735p3_reset(esp_lcd_panel_t *panel);
static esp_err_t panel_st7735p3_init(esp_lcd_panel_t *panel);
static esp_err_t panel_st7735p3_draw_bitmap(esp_lcd_panel_t *panel,
    int x_start, int y_start, int x_end, int y_end, const void *color_data);
static esp_err_t panel_st7735p3_invert_color(esp_lcd_panel_t *panel, bool invert_color_data);
static esp_err_t panel_st7735p3_mirror(esp_lcd_panel_t *panel, bool mirror_x, bool mirror_y);
static esp_err_t panel_st7735p3_swap_xy(esp_lcd_panel_t *panel, bool swap_axes);
static esp_err_t panel_st7735p3_set_gap(esp_lcd_panel_t *panel, int x_gap, int y_gap);
static esp_err_t panel_st7735p3_disp_on_off(esp_lcd_panel_t *panel, bool off);

typedef struct {
    esp_lcd_panel_t base;
    esp_lcd_panel_io_handle_t io;
    int reset_gpio_num;
    int x_gap;
    int y_gap;
    uint8_t fb_bits_per_pixel;
    uint8_t madctl_val;
    uint8_t colmod_val;
    bool swap_color_bytes;      /*<! Swap RGB565 bytes: ESP32 is little-endian, panel expects big-endian */
    const st7735p3_lcd_init_cmd_t *init_cmds;
    uint16_t init_cmds_size;
    struct {
        unsigned int reset_level: 1;
    } flags;
} st7735p3_panel_t;

esp_err_t esp_lcd_new_panel_st7735p3(const esp_lcd_panel_io_handle_t io,
                                     const esp_lcd_panel_dev_config_t *panel_dev_config,
                                     esp_lcd_panel_handle_t *ret_panel)
{
    esp_err_t ret = ESP_OK;
    st7735p3_panel_t *st7735p3 = NULL;
    gpio_config_t io_conf = { 0 };

    ESP_GOTO_ON_FALSE(io && panel_dev_config && ret_panel, ESP_ERR_INVALID_ARG, err, TAG, "invalid argument");
    st7735p3 = (st7735p3_panel_t *)calloc(1, sizeof(st7735p3_panel_t));
    ESP_GOTO_ON_FALSE(st7735p3, ESP_ERR_NO_MEM, err, TAG, "no mem for st7735p3 panel");

    if (panel_dev_config->reset_gpio_num >= 0) {
        io_conf.mode = GPIO_MODE_OUTPUT;
        io_conf.pin_bit_mask = 1ULL << panel_dev_config->reset_gpio_num;
        ESP_GOTO_ON_ERROR(gpio_config(&io_conf), err, TAG, "configure GPIO for RST line failed");
    }

    switch (panel_dev_config->rgb_ele_order) {
    case LCD_RGB_ELEMENT_ORDER_RGB:
        st7735p3->madctl_val = 0;
        break;
    case LCD_RGB_ELEMENT_ORDER_BGR:
        st7735p3->madctl_val |= LCD_CMD_BGR_BIT;
        break;
    default:
        ESP_GOTO_ON_FALSE(false, ESP_ERR_NOT_SUPPORTED, err, TAG, "unsupported RGB element order");
        break;
    }

    // ST7735 COLMOD encoding: 0x05 = 16-bit RGB565, 0x06 = 18-bit RGB666
    switch (panel_dev_config->bits_per_pixel) {
    case 16:
        st7735p3->colmod_val = 0x05;
        st7735p3->fb_bits_per_pixel = 16;
        break;
    case 18:
        st7735p3->colmod_val = 0x06;
        st7735p3->fb_bits_per_pixel = 24;
        break;
    default:
        ESP_GOTO_ON_FALSE(false, ESP_ERR_NOT_SUPPORTED, err, TAG, "unsupported pixel width");
        break;
    }

    st7735p3->io = io;
    st7735p3->reset_gpio_num = panel_dev_config->reset_gpio_num;
    st7735p3->flags.reset_level = panel_dev_config->flags.reset_active_high;
    // Byte-order handling mirrors the ESP-IDF ST7789 driver: only swap in
    // software when the data is little-endian. esp_lv_adapter's flush_default
    // (interface==OTHER, tear_avoid=NONE) already calls lv_draw_sw_rgb565_swap
    // once before draw_bitmap, so with data_endian=BIG we must NOT swap again
    // here -- the double swap would invert red/blue (the original "颜色不对"
    // that got this driver abandoned). ST7735 has no RAMCTRL, so when a swap
    // *is* needed (little-endian path) it is done in software, not by the panel.
    st7735p3->swap_color_bytes = (panel_dev_config->data_endian == LCD_RGB_DATA_ENDIAN_LITTLE);

    if (panel_dev_config->vendor_config) {
        st7735p3->init_cmds = ((st7735p3_vendor_config_t *)panel_dev_config->vendor_config)->init_cmds;
        st7735p3->init_cmds_size = ((st7735p3_vendor_config_t *)panel_dev_config->vendor_config)->init_cmds_size;
    }
    st7735p3->base.del = panel_st7735p3_del;
    st7735p3->base.reset = panel_st7735p3_reset;
    st7735p3->base.init = panel_st7735p3_init;
    st7735p3->base.draw_bitmap = panel_st7735p3_draw_bitmap;
    st7735p3->base.invert_color = panel_st7735p3_invert_color;
    st7735p3->base.set_gap = panel_st7735p3_set_gap;
    st7735p3->base.mirror = panel_st7735p3_mirror;
    st7735p3->base.swap_xy = panel_st7735p3_swap_xy;
    st7735p3->base.disp_on_off = panel_st7735p3_disp_on_off;
    st7735p3->base.disp_sleep = NULL;
    *ret_panel = &(st7735p3->base);
    ESP_LOGD(TAG, "new st7735p3 panel @%p", st7735p3);

    ESP_LOGI(TAG, "LCD panel create success, version: 1.0.0");
    return ESP_OK;

err:
    if (st7735p3) {
        if (panel_dev_config->reset_gpio_num >= 0) {
            gpio_reset_pin(panel_dev_config->reset_gpio_num);
        }
        free(st7735p3);
    }
    return ret;
}

static esp_err_t panel_st7735p3_del(esp_lcd_panel_t *panel)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    if (st7735p3->reset_gpio_num >= 0) {
        gpio_reset_pin(st7735p3->reset_gpio_num);
    }
    ESP_LOGD(TAG, "del st7735p3 panel @%p", st7735p3);
    free(st7735p3);
    return ESP_OK;
}

static esp_err_t panel_st7735p3_reset(esp_lcd_panel_t *panel)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7735p3->io;

    if (st7735p3->reset_gpio_num >= 0) {
        // Assert reset
        gpio_set_level(st7735p3->reset_gpio_num, st7735p3->flags.reset_level);
        vTaskDelay(pdMS_TO_TICKS(10));
        // Release reset
        gpio_set_level(st7735p3->reset_gpio_num, !st7735p3->flags.reset_level);
        vTaskDelay(pdMS_TO_TICKS(120));
    } else {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_SWRESET, NULL, 0), TAG, "SW reset failed");
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    return ESP_OK;
}

static esp_err_t panel_st7735p3_init(esp_lcd_panel_t *panel)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7735p3->io;

    // Send vendor init commands (must include SLPOUT, MADCTL, COLMOD, DISPON)
    if (st7735p3->init_cmds && st7735p3->init_cmds_size > 0) {
        bool has_madctl = false;
        bool has_colmod = false;
        for (int i = 0; i < st7735p3->init_cmds_size; i++) {
            if (st7735p3->init_cmds[i].cmd == LCD_CMD_MADCTL) {
                has_madctl = true;
                st7735p3->madctl_val = ((uint8_t *)st7735p3->init_cmds[i].data)[0];
            }
            if (st7735p3->init_cmds[i].cmd == LCD_CMD_COLMOD) {
                has_colmod = true;
                st7735p3->colmod_val = ((uint8_t *)st7735p3->init_cmds[i].data)[0];
            }
            ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io,
                st7735p3->init_cmds[i].cmd,
                st7735p3->init_cmds[i].data,
                st7735p3->init_cmds[i].data_bytes), TAG, "send init cmd failed");
            vTaskDelay(pdMS_TO_TICKS(st7735p3->init_cmds[i].delay_ms));
        }

        // If init commands did not include MADCTL or COLMOD, send driver defaults
        if (!has_madctl) {
            ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_MADCTL,
                (uint8_t[]){ st7735p3->madctl_val }, 1), TAG, "MADCTL failed");
        }
        if (!has_colmod) {
            ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_COLMOD,
                (uint8_t[]){ st7735p3->colmod_val }, 1), TAG, "COLMOD failed");
        }
    } else {
        // No vendor init commands — send minimal init
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_SLPOUT, NULL, 0), TAG, "SLPOUT failed");
        vTaskDelay(pdMS_TO_TICKS(120));
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_MADCTL,
            (uint8_t[]){ st7735p3->madctl_val }, 1), TAG, "MADCTL failed");
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_COLMOD,
            (uint8_t[]){ st7735p3->colmod_val }, 1), TAG, "COLMOD failed");
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_DISPON, NULL, 0), TAG, "DISPON failed");
    }

    ESP_LOGD(TAG, "panel init done");
    return ESP_OK;
}

static void swap_color_bytes(uint8_t *data, size_t len)
{
    // Swap every pair of bytes for RGB565: [B0,B1] → [B1,B0]
    for (size_t i = 0; i < len; i += 2) {
        uint8_t tmp = data[i];
        data[i] = data[i + 1];
        data[i + 1] = tmp;
    }
}

static esp_err_t panel_st7735p3_draw_bitmap(esp_lcd_panel_t *panel,
    int x_start, int y_start, int x_end, int y_end, const void *color_data)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    assert((x_start < x_end) && (y_start < y_end) && "start must be smaller than end");
    esp_lcd_panel_io_handle_t io = st7735p3->io;

    x_start += st7735p3->x_gap;
    x_end += st7735p3->x_gap;
    y_start += st7735p3->y_gap;
    y_end += st7735p3->y_gap;

    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_CASET, (uint8_t[]) {
        (x_start >> 8) & 0xFF,
        x_start & 0xFF,
        ((x_end - 1) >> 8) & 0xFF,
        (x_end - 1) & 0xFF,
    }, 4), TAG, "CASET failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_RASET, (uint8_t[]) {
        (y_start >> 8) & 0xFF,
        y_start & 0xFF,
        ((y_end - 1) >> 8) & 0xFF,
        (y_end - 1) & 0xFF,
    }, 4), TAG, "RASET failed");

    size_t len = (x_end - x_start) * (y_end - y_start) * st7735p3->fb_bits_per_pixel / 8;

    if (st7735p3->swap_color_bytes) {
        // ESP32 is little-endian but ST7735 expects high byte first.
        // ST7789 handles this via RAMCTRL register, but ST7735 has none.
        // The buffer belongs to LVGL and won't be reused until we return.
        swap_color_bytes((uint8_t *)color_data, len);
    }

    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_color(io, LCD_CMD_RAMWR, color_data, len), TAG, "RAMWR failed");

    return ESP_OK;
}

static esp_err_t panel_st7735p3_invert_color(esp_lcd_panel_t *panel, bool invert_color_data)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7735p3->io;
    int command = invert_color_data ? LCD_CMD_INVON : LCD_CMD_INVOFF;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, command, NULL, 0), TAG, "invert failed");
    return ESP_OK;
}

static esp_err_t panel_st7735p3_mirror(esp_lcd_panel_t *panel, bool mirror_x, bool mirror_y)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7735p3->io;
    if (mirror_x) st7735p3->madctl_val |= LCD_CMD_MX_BIT;
    else          st7735p3->madctl_val &= ~LCD_CMD_MX_BIT;
    if (mirror_y) st7735p3->madctl_val |= LCD_CMD_MY_BIT;
    else          st7735p3->madctl_val &= ~LCD_CMD_MY_BIT;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_MADCTL,
        (uint8_t[]){ st7735p3->madctl_val }, 1), TAG, "mirror failed");
    return ESP_OK;
}

static esp_err_t panel_st7735p3_swap_xy(esp_lcd_panel_t *panel, bool swap_axes)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7735p3->io;
    if (swap_axes) st7735p3->madctl_val |= LCD_CMD_MV_BIT;
    else           st7735p3->madctl_val &= ~LCD_CMD_MV_BIT;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_MADCTL,
        (uint8_t[]){ st7735p3->madctl_val }, 1), TAG, "swap_xy failed");
    return ESP_OK;
}

static esp_err_t panel_st7735p3_set_gap(esp_lcd_panel_t *panel, int x_gap, int y_gap)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    st7735p3->x_gap = x_gap;
    st7735p3->y_gap = y_gap;
    return ESP_OK;
}

static esp_err_t panel_st7735p3_disp_on_off(esp_lcd_panel_t *panel, bool on_off)
{
    st7735p3_panel_t *st7735p3 = __containerof(panel, st7735p3_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7735p3->io;
    int command = on_off ? LCD_CMD_DISPON : LCD_CMD_DISPOFF;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, command, NULL, 0), TAG, "disp_on_off failed");
    return ESP_OK;
}
