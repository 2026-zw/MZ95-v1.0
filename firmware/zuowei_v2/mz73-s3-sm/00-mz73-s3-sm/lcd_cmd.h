#ifndef __LCD_CMD_H__
#define __LCD_CMD_H__

#ifdef __cplusplus
extern "C"
{
#endif

#ifdef CONFIG_MZ73_LCD_ST7796_240X240
#include "esp_lcd_st7796.h"

/* ST7796 240x240 LCD初始化命令序列 */
static const st7796_lcd_init_cmd_t st7796_vendor_init_cmds[] = {
    // ----- CMD2 -----
    {0xF0, (uint8_t[]){0x01}, 1, 0},
    {0xF1, (uint8_t[]){0x01}, 1, 0},
    {0x7A, (uint8_t[]){0x83}, 1, 0},
    {0xB0, (uint8_t[]){0x5E}, 1, 0},
    {0xB1, (uint8_t[]){0x55}, 1, 0},
    {0xB2, (uint8_t[]){0x24}, 1, 0},
    {0xB4, (uint8_t[]){0xA7}, 1, 0},
    {0xB5, (uint8_t[]){0x54}, 1, 0},
    {0xB6, (uint8_t[]){0x8B}, 1, 0},
    {0xB7, (uint8_t[]){0x50}, 1, 0},
    {0xBA, (uint8_t[]){0x00}, 1, 0},
    {0xBB, (uint8_t[]){0x08}, 1, 0},
    {0xBC, (uint8_t[]){0x08}, 1, 0},
    {0xBD, (uint8_t[]){0x00}, 1, 0},
    {0xC0, (uint8_t[]){0x80}, 1, 0},
    {0xC1, (uint8_t[]){0x08}, 1, 0},
    {0xC2, (uint8_t[]){0x54}, 1, 0},
    {0xC3, (uint8_t[]){0x80}, 1, 0},
    {0xC4, (uint8_t[]){0x08}, 1, 0},
    {0xC5, (uint8_t[]){0x54}, 1, 0},
    {0xC6, (uint8_t[]){0xA9}, 1, 0},
    {0xC7, (uint8_t[]){0x41}, 1, 0},
    {0xC8, (uint8_t[]){0x51}, 1, 0},
    {0xC9, (uint8_t[]){0xA9}, 1, 0},
    {0xCA, (uint8_t[]){0x41}, 1, 0},
    {0xCB, (uint8_t[]){0x51}, 1, 0},
    {0xD0, (uint8_t[]){0x80}, 1, 0},
    {0xD1, (uint8_t[]){0xF0}, 1, 0},
    {0xD2, (uint8_t[]){0xF0}, 1, 0},
    {0xF5, (uint8_t[]){0x00, 0xA5}, 2, 0},
    {0xDD, (uint8_t[]){0x36}, 1, 0},
    {0xDE, (uint8_t[]){0x36}, 1, 0},

    {0xF0, (uint8_t[]){0x02}, 1, 0},
    {0xF1, (uint8_t[]){0x01}, 1, 0},
    {0xE0, (uint8_t[]){0xF0, 0x16, 0x1C, 0x0A, 0x0A, 0x06, 0x3E, 0x33, 0x53, 0x07, 0x14, 0x13, 0x31, 0x35}, 14, 0},
    {0xE1, (uint8_t[]){0xF0, 0x16, 0x1C, 0x0A, 0x0A, 0x06, 0x3E, 0x33, 0x53, 0x07, 0x14, 0x13, 0x31, 0x35}, 14, 0},

    // ----- GIP -----
    {0xF0, (uint8_t[]){0x10}, 1, 0},
    {0xF3, (uint8_t[]){0x10}, 1, 0},
    {0xE0, (uint8_t[]){0x0B}, 1, 0},
    {0xE1, (uint8_t[]){0x00}, 1, 0},
    {0xE2, (uint8_t[]){0x00}, 1, 0},
    {0xE3, (uint8_t[]){0x00}, 1, 0},
    {0xE4, (uint8_t[]){0xE0}, 1, 0},
    {0xE5, (uint8_t[]){0x06}, 1, 0},
    {0xE6, (uint8_t[]){0x21}, 1, 0},
    {0xE7, (uint8_t[]){0x80}, 1, 0},
    {0xE8, (uint8_t[]){0x0A}, 1, 0},
    {0xE9, (uint8_t[]){0x00}, 1, 0},
    {0xEA, (uint8_t[]){0x04}, 1, 0},
    {0xEB, (uint8_t[]){0x00}, 1, 0},
    {0xEC, (uint8_t[]){0x00}, 1, 0},
    {0xED, (uint8_t[]){0x24}, 1, 0},
    {0xEE, (uint8_t[]){0x00}, 1, 0},
    {0xEF, (uint8_t[]){0x00}, 1, 0},
    {0xF8, (uint8_t[]){0xFF}, 1, 0},
    {0xF9, (uint8_t[]){0x00}, 1, 0},
    {0xFA, (uint8_t[]){0x00}, 1, 0},
    {0xFB, (uint8_t[]){0x30}, 1, 0},
    {0xFC, (uint8_t[]){0x00}, 1, 0},
    {0xFD, (uint8_t[]){0x00}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xFF, (uint8_t[]){0x00}, 1, 0},

    {0x60, (uint8_t[]){0x40}, 1, 0},
    {0x61, (uint8_t[]){0x08}, 1, 0},
    {0x62, (uint8_t[]){0x00}, 1, 0},
    {0x63, (uint8_t[]){0x41}, 1, 0},
    {0x64, (uint8_t[]){0xED}, 1, 0},
    {0x65, (uint8_t[]){0x00}, 1, 0},
    {0x66, (uint8_t[]){0x40}, 1, 0},
    {0x67, (uint8_t[]){0x00}, 1, 0},
    {0x68, (uint8_t[]){0x00}, 1, 0},
    {0x69, (uint8_t[]){0x40}, 1, 0},
    {0x6A, (uint8_t[]){0x00}, 1, 0},
    {0x6B, (uint8_t[]){0x00}, 1, 0},

    {0x70, (uint8_t[]){0x40}, 1, 0},
    {0x71, (uint8_t[]){0x07}, 1, 0},
    {0x72, (uint8_t[]){0x00}, 1, 0},
    {0x73, (uint8_t[]){0x41}, 1, 0},
    {0x74, (uint8_t[]){0xEC}, 1, 0},
    {0x75, (uint8_t[]){0x00}, 1, 0},
    {0x76, (uint8_t[]){0x40}, 1, 0},
    {0x77, (uint8_t[]){0x00}, 1, 0},
    {0x78, (uint8_t[]){0x00}, 1, 0},
    {0x79, (uint8_t[]){0x40}, 1, 0},
    {0x7A, (uint8_t[]){0x00}, 1, 0},
    {0x7B, (uint8_t[]){0x00}, 1, 0},

    {0x80, (uint8_t[]){0x48}, 1, 0},
    {0x81, (uint8_t[]){0x00}, 1, 0},
    {0x82, (uint8_t[]){0x0A}, 1, 0},
    {0x83, (uint8_t[]){0x01}, 1, 0},
    {0x84, (uint8_t[]){0xEA}, 1, 0},
    {0x85, (uint8_t[]){0x00}, 1, 0},
    {0x86, (uint8_t[]){0x00}, 1, 0},
    {0x87, (uint8_t[]){0x00}, 1, 0},

    {0x88, (uint8_t[]){0x48}, 1, 0},
    {0x89, (uint8_t[]){0x00}, 1, 0},
    {0x8A, (uint8_t[]){0x0C}, 1, 0},
    {0x8B, (uint8_t[]){0x01}, 1, 0},
    {0x8C, (uint8_t[]){0xEC}, 1, 0},
    {0x8D, (uint8_t[]){0x00}, 1, 0},
    {0x8E, (uint8_t[]){0x00}, 1, 0},
    {0x8F, (uint8_t[]){0x00}, 1, 0},

    {0x90, (uint8_t[]){0x48}, 1, 0},
    {0x91, (uint8_t[]){0x00}, 1, 0},
    {0x92, (uint8_t[]){0x0E}, 1, 0},
    {0x93, (uint8_t[]){0x01}, 1, 0},
    {0x94, (uint8_t[]){0xEE}, 1, 0},
    {0x95, (uint8_t[]){0x00}, 1, 0},
    {0x96, (uint8_t[]){0x00}, 1, 0},
    {0x97, (uint8_t[]){0x00}, 1, 0},

    {0x98, (uint8_t[]){0x48}, 1, 0},
    {0x99, (uint8_t[]){0x00}, 1, 0},
    {0x9A, (uint8_t[]){0x10}, 1, 0},
    {0x9B, (uint8_t[]){0x01}, 1, 0},
    {0x9C, (uint8_t[]){0xF0}, 1, 0},
    {0x9D, (uint8_t[]){0x00}, 1, 0},
    {0x9E, (uint8_t[]){0x00}, 1, 0},
    {0x9F, (uint8_t[]){0x00}, 1, 0},

    {0xA0, (uint8_t[]){0x48}, 1, 0},
    {0xA1, (uint8_t[]){0x00}, 1, 0},
    {0xA2, (uint8_t[]){0x09}, 1, 0},
    {0xA3, (uint8_t[]){0x01}, 1, 0},
    {0xA4, (uint8_t[]){0xE9}, 1, 0},
    {0xA5, (uint8_t[]){0x00}, 1, 0},
    {0xA6, (uint8_t[]){0x00}, 1, 0},
    {0xA7, (uint8_t[]){0x00}, 1, 0},

    {0xA8, (uint8_t[]){0x48}, 1, 0},
    {0xA9, (uint8_t[]){0x00}, 1, 0},
    {0xAA, (uint8_t[]){0x0B}, 1, 0},
    {0xAB, (uint8_t[]){0x01}, 1, 0},
    {0xAC, (uint8_t[]){0xEB}, 1, 0},
    {0xAD, (uint8_t[]){0x00}, 1, 0},
    {0xAE, (uint8_t[]){0x00}, 1, 0},
    {0xAF, (uint8_t[]){0x00}, 1, 0},

    {0xB0, (uint8_t[]){0x48}, 1, 0},
    {0xB1, (uint8_t[]){0x00}, 1, 0},
    {0xB2, (uint8_t[]){0x0D}, 1, 0},
    {0xB3, (uint8_t[]){0x01}, 1, 0},
    {0xB4, (uint8_t[]){0xED}, 1, 0},
    {0xB5, (uint8_t[]){0x00}, 1, 0},
    {0xB6, (uint8_t[]){0x00}, 1, 0},
    {0xB7, (uint8_t[]){0x00}, 1, 0},

    {0xB8, (uint8_t[]){0x48}, 1, 0},
    {0xB9, (uint8_t[]){0x00}, 1, 0},
    {0xBA, (uint8_t[]){0x0F}, 1, 0},
    {0xBB, (uint8_t[]){0x01}, 1, 0},
    {0xBC, (uint8_t[]){0xEF}, 1, 0},
    {0xBD, (uint8_t[]){0x00}, 1, 0},
    {0xBE, (uint8_t[]){0x00}, 1, 0},
    {0xBF, (uint8_t[]){0x00}, 1, 0},

    {0xC0, (uint8_t[]){0x88}, 1, 0},
    {0xC1, (uint8_t[]){0x99}, 1, 0},
    {0xC2, (uint8_t[]){0x01}, 1, 0},
    {0xC3, (uint8_t[]){0xAA}, 1, 0},
    {0xC4, (uint8_t[]){0xBB}, 1, 0},
    {0xC5, (uint8_t[]){0x74}, 1, 0},
    {0xC6, (uint8_t[]){0x65}, 1, 0},
    {0xC7, (uint8_t[]){0x56}, 1, 0},
    {0xC8, (uint8_t[]){0x47}, 1, 0},
    {0xC9, (uint8_t[]){0x10}, 1, 0},

    {0xD0, (uint8_t[]){0x88}, 1, 0},
    {0xD1, (uint8_t[]){0x99}, 1, 0},
    {0xD2, (uint8_t[]){0x01}, 1, 0},
    {0xD3, (uint8_t[]){0xAA}, 1, 0},
    {0xD4, (uint8_t[]){0xBB}, 1, 0},
    {0xD5, (uint8_t[]){0x74}, 1, 0},
    {0xD6, (uint8_t[]){0x65}, 1, 0},
    {0xD7, (uint8_t[]){0x56}, 1, 0},
    {0xD8, (uint8_t[]){0x47}, 1, 0},
    {0xD9, (uint8_t[]){0x10}, 1, 0},

    // ----- Test -----
    {0xF0, (uint8_t[]){0x08}, 1, 0},
    {0xF2, (uint8_t[]){0x08}, 1, 0},
    {0x71, (uint8_t[]){0x03}, 1, 0},
    {0x73, (uint8_t[]){0x30}, 1, 0},
    {0x76, (uint8_t[]){0x00}, 1, 0},
    {0x78, (uint8_t[]){0x33}, 1, 0},
    {0x79, (uint8_t[]){0x01}, 1, 0},
    {0x7B, (uint8_t[]){0xFA}, 1, 0},
    {0x7E, (uint8_t[]){0x16}, 1, 0},
    {0x86, (uint8_t[]){0x55}, 1, 0},
    {0x89, (uint8_t[]){0x61}, 1, 0},
    {0x8A, (uint8_t[]){0x00}, 1, 0},

    {0xF0, (uint8_t[]){0x01}, 1, 0},
    {0xF1, (uint8_t[]){0x01}, 1, 0},
    {0xA0, (uint8_t[]){0x0B}, 1, 0},

    // Repeated (A3=0x2A~0x33), A5=0xC3, each followed by 1ms delay
    {0xA3, (uint8_t[]){0x2A}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x2B}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x2C}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x2D}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x2E}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x2F}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x30}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x31}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x32}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},
    {0xA3, (uint8_t[]){0x33}, 1, 0},
    {0xA5, (uint8_t[]){0xC3}, 1, 1},

    {0xA0, (uint8_t[]){0x09}, 1, 0},

    // ---- Final page & format ----
    {0xF0, (uint8_t[]){0x00}, 1, 0},
    {0xF1, (uint8_t[]){0x10}, 1, 0},
    {0xF2, (uint8_t[]){0x84}, 1, 0},
    {0xF3, (uint8_t[]){0x01}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},   // RGB565
    {0x21, NULL, 0, 0},          // Display Inversion ON (no params)
    {0x11, (uint8_t[]){0x00}, 1, 120}, // Sleep Out + 120ms
    {0x29, (uint8_t[]){0x00}, 1, 0},   // Display ON
};

#define ST7796_VENDOR_INIT_CMDS_SIZE (sizeof(st7796_vendor_init_cmds) / sizeof(st7796_lcd_init_cmd_t))

#endif /* CONFIG_MZ73_LCD_ST7796_240X240 */

#ifdef CONFIG_MZ73_LCD_ST7735P3_128X128

#include "esp_lcd_st7735p3.h"

/* ST7735P3 128x128 FULL init command sequence.
 * Based on ST7735P3+Truly0.85(HE366-009T2BZC)+GAMMAR2.2.INI
 *
 * Sent via esp_lcd_panel_io_tx_param() during init.
 */
static const st7735p3_lcd_init_cmd_t st7735p3_vendor_init_cmds[] = {
    // Sleep out + 120ms
    {0x11, NULL, 0, 120},
    // Enable command 2 (PWCTRL1)
    {0xF0, (uint8_t[]){0x11}, 1, 0},
    // NV memory write
    {0xD6, (uint8_t[]){0xCB}, 1, 0},
    // Frame rate control (normal mode)
    {0xB1, (uint8_t[]){0x05, 0x4C, 0x4C}, 3, 0},
    // Frame rate control (idle mode)
    {0xB2, (uint8_t[]){0x05, 0x4C, 0x4C}, 3, 0},
    // Frame rate control (partial mode + full colors)
    {0xB3, (uint8_t[]){0x05, 0x4C, 0x4C, 0x05, 0x4C, 0x4C}, 6, 0},
    // Dot inversion
    {0xB4, (uint8_t[]){0x03}, 1, 0},
    // Power control 1
    {0xC0, (uint8_t[]){0x62, 0x02, 0x84}, 3, 0},
    // Power control 2 (VGH=15V, VGL=-10V)
    {0xC1, (uint8_t[]){0x05}, 1, 0},
    // Power control 3 (normal mode)
    {0xC2, (uint8_t[]){0x0D, 0x00}, 2, 0},
    // Power control 4 (idle mode)
    {0xC3, (uint8_t[]){0x8D, 0x2A}, 2, 0},
    // Power control 5 (partial mode + full colors)
    {0xC4, (uint8_t[]){0x8D, 0xEE}, 2, 0},
    // VCOM control
    {0xC5, (uint8_t[]){0x18}, 1, 0},
    // Gamma sequence (positive) — Gamma 2.2
    {0xE0, (uint8_t[]){0x0C, 0x0B, 0x08, 0x08, 0x17, 0x0F, 0x08, 0x0D,
                        0x0E, 0x11, 0x1C, 0x38, 0x00, 0x08, 0x03, 0x3F}, 16, 0},
    // Gamma sequence (negative) — Gamma 2.2
    {0xE1, (uint8_t[]){0x09, 0x0D, 0x05, 0x0D, 0x19, 0x11, 0x0B, 0x10,
                        0x11, 0x16, 0x1E, 0x39, 0x00, 0x04, 0x05, 0x3F}, 16, 0},
    // Tearing effect line on (V-blanking only)
    {0x35, (uint8_t[]){0x00}, 1, 0},
    // COLMOD: 16-bit RGB565 (ST7735 encoding: 0x05, NOT ST7789's 0x55)
    {0x3A, (uint8_t[]){0x05}, 1, 0},
    // MADCTL: MX=1, MY=1, BGR=1
    {0x36, (uint8_t[]){0xC8}, 1, 0},
    // CASET: column 0..127 (128 cols, no offset)
    {0x2A, (uint8_t[]){0x00, 0x00, 0x00, 0x7F}, 4, 0},
    // RASET: row 14..173 (160 rows, Y offset=14)
    {0x2B, (uint8_t[]){0x00, 0x0E, 0x00, 0xAD}, 4, 0},
    // Display on
    {0x29, NULL, 0, 0},
};

#define ST7735P3_VENDOR_INIT_CMDS_SIZE (sizeof(st7735p3_vendor_init_cmds) / sizeof(st7735p3_lcd_init_cmd_t))

#endif /* CONFIG_MZ73_LCD_ST7735P3_128X128 */

#ifdef __cplusplus
}
#endif

#endif /* __LCD_CMD_H__ */