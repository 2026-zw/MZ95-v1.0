#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

#define BOOT_BUTTON_GPIO GPIO_NUM_0
#define DC_IN_GPIO GPIO_NUM_16
#define VBAT_DET_GPIO GPIO_NUM_8
#define MCU_SLEEP_GPIO GPIO_NUM_1

// DC/USB 插入检测（原理图：VBUS --R6(1K)--> DC_IN/GPIO16 --R7(2K)--> GND）。
// 插入时约 3.3V 为高电平，拔掉时被 R7 拉到 0V。
// 用于「无操作自动关机」：只在电池供电时才自动关机。
#define DC_IN_ACTIVE_LEVEL 1

// 单根线，三个触摸按键
#define TOUCH_TX GPIO_NUM_21

// motor
#define MOTO1_EN GPIO_NUM_14  //震动马达

//6824
#define CODEC_TX_GPIO GPIO_NUM_2
#define CODEC_RX_GPIO GPIO_NUM_3

#define CONFIG_POWER_ON_SOUNDS
#define CONFIG_NET_STA_SOUNDS

//monitor
#define LCD_BL_GPIO GPIO_NUM_17
#define LCD_CS_GPIO GPIO_NUM_47
#define LCD_CLK_GPIO GPIO_NUM_41
#define LCD_RESET_GPIO GPIO_NUM_48
#define LCD_SDA_GPIO GPIO_NUM_40
#define LCD_DC_GPIO GPIO_NUM_39

//SC7A20-G sensor
// 原理图 U1（已按 PDF 复核）：pin2 SDX->I2C_SDA、pin12 SCX->I2C_SCL
// （GPIO 侧：GPIO45=I2C_SDA、GPIO46=I2C_SCL，与 git 基线一致）；R31/R33 是
// SDA/SCL 的 10K 上拉到 VDD3V3；pin3 VDIO / pin7 VDD 接 VDD3V3 并有 C1/C2 去耦。
// ⚠ 硬件隐患（原理图复核结论，代码无法弥补）：
//   * pin10 CSB 悬空、无网络标号 —— SC7A20 要求 I2C 模式 CS 接高，否则可能进 SPI 模式；
//   * pin11 NC 反而被接到了 VDD3V3（疑似把 CS 的脚位搞错了）；
//   * pin1 SDO 悬空 —— 地址不确定（0x18 还是 0x19）。详见 doc/power_management.md。
// 注意 GPIO45/46 同时是 ESP32-S3 的 strapping 脚，但只在复位瞬间被采样，运行期做 I2C 没问题。
#define I2C_SCL_GPIO GPIO_NUM_46
#define I2C_SDA_GPIO GPIO_NUM_45
// 用 I2C_NUM_1：与同厂 SC7A20 那几块板（mz88-xn-s3 等）的 InitializeSc7a20 一致。
#define GSENSOR_I2C_PORT I2C_NUM_1
#define GSENSOR_I2C_FREQ_HZ 400000

// ===================== 电池电压采样（电源管理） =====================
// 原理图「充电」页：VCC(电池) --R19(5.1K)--> VBAT_DET/GPIO8 --R20(10K)--> GND，
// VBAT_DET 另有 C30(104) 滤波到 GND。GPIO8 在 ESP32-S3 上就是 ADC1_CH7。
// 分压比 = 10K/(5.1K+10K) = 0.6623；满电 4.2V -> 引脚 2.78V（12dB 量程内不饱和）。
#define VBAT_DET_ADC_CHANNEL 7  // ADC1_CH7（= GPIO8）
#define VBAT_DET_DIVIDER_UPPER_KOHM 5.1f  // R19
#define VBAT_DET_DIVIDER_LOWER_KOHM 10.0f // R20

//4G
#define RX_4G_GPIO GPIO_NUM_44
#define TX_4G_GPIO GPIO_NUM_43


// LCD Resolution Configuration
#ifdef CONFIG_MZ73_LCD_ST7796_240X240
#define DISPLAY_WIDTH 240
#define DISPLAY_HEIGHT 240
#define DISPLAY_OFFSET_X 0
#define DISPLAY_OFFSET_Y 0
#define DISPLAY_MIRROR_X false
#define DISPLAY_MIRROR_Y false
#define DISPLAY_SWAP_XY false
#define DISPLAY_INVERT_COLOR true
#define DISPLAY_RGB_ORDER LCD_RGB_ELEMENT_ORDER_RGB
#elif defined(CONFIG_MZ73_LCD_GC9D01_240X240)
#define DISPLAY_WIDTH 240
#define DISPLAY_HEIGHT 240
#define DISPLAY_OFFSET_X 0
#define DISPLAY_OFFSET_Y 0
#define DISPLAY_RGB_ORDER LCD_RGB_ELEMENT_ORDER_RGB
#elif defined(CONFIG_MZ73_LCD_ST7735P3_128X128)
#define DISPLAY_WIDTH 128
#define DISPLAY_HEIGHT 160
#define DISPLAY_OFFSET_X 0
#define DISPLAY_OFFSET_Y 14
#define DISPLAY_MIRROR_X true
#define DISPLAY_MIRROR_Y true
#define DISPLAY_SWAP_XY false
#define DISPLAY_INVERT_COLOR true
#define DISPLAY_RGB_ORDER LCD_RGB_ELEMENT_ORDER_BGR
#elif defined(CONFIG_MZ73_LCD_GC9D01N_160X160)
// GC9D01N 160x160 —— 独立驱动 esp_lcd_gc9d01n（GZP2/AI_LX_GZP2_FP 移植）
// 时序取源板实测可用值：SPI mode 0、40MHz、不反色、RGB。
#define DISPLAY_WIDTH 160
#define DISPLAY_HEIGHT 160
#define DISPLAY_OFFSET_X 0
#define DISPLAY_OFFSET_Y 0
#define DISPLAY_MIRROR_X false
#define DISPLAY_MIRROR_Y false
#define DISPLAY_SWAP_XY false
#define DISPLAY_INVERT_COLOR false
#define DISPLAY_RGB_ORDER LCD_RGB_ELEMENT_ORDER_RGB
#define DISPLAY_SPI_MODE 0
#define DISPLAY_PCLK_HZ (40 * 1000 * 1000)
#else
// Default: CONFIG_MZ73_LCD_GC9D01_160X160
#define DISPLAY_WIDTH 160
#define DISPLAY_HEIGHT 160
#define DISPLAY_OFFSET_X 0
#define DISPLAY_OFFSET_Y 0
#define DISPLAY_RGB_ORDER LCD_RGB_ELEMENT_ORDER_RGB
#endif

// 其余面板沿用本板原有 SPI 时序（mode 3 / 20MHz），仅 GC9D01N 分支在上方覆盖。
#ifndef DISPLAY_SPI_MODE
#define DISPLAY_SPI_MODE 3
#endif
#ifndef DISPLAY_PCLK_HZ
#define DISPLAY_PCLK_HZ (20 * 1000 * 1000)
#endif

#ifndef DISPLAY_INVERT_COLOR
#define DISPLAY_INVERT_COLOR false
#endif
#ifndef DISPLAY_SWAP_XY
#define DISPLAY_SWAP_XY false
#endif
#ifndef DISPLAY_MIRROR_X
#define DISPLAY_MIRROR_X false
#endif
#ifndef DISPLAY_MIRROR_Y
#define DISPLAY_MIRROR_Y false
#endif
#ifndef DISPLAY_RGB_ORDER
#define DISPLAY_RGB_ORDER LCD_RGB_ELEMENT_ORDER_RGB
#endif

#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false


#endif // _BOARD_CONFIG_H_  "https://ai-mcp.mrptc.com"
#ifndef DEVICE_MCP_SERVER_BASE
#define DEVICE_MCP_SERVER_BASE "http://192.168.10.230:5007"  
#endif
#ifndef DEVICE_MCP_AUTH_TOKEN
#define DEVICE_MCP_AUTH_TOKEN  "a8bbf1a9f01fbc7c9fd3703f843cf5eb1c9cfe73b3d3d95f951440893e560789"
#endif
// Shared Device MCP credentials: Authorization header only; never log the token.

