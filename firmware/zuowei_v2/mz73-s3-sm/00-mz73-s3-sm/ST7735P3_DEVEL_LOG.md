# ST7735P3 (Truly 0.85" HE366-009T2BZC) 屏幕驱动开发记录

> 2026-07-15

## 概述

为 MZ73-S3-SM 开发板新增 ST7735P3 + Truly 0.85" (HE366-009T2BZC) + Gamma 2.2 屏幕支持，通过 `idf.py menuconfig` 可选择。

## 新增/修改文件

| 文件 | 操作 | 说明 |
|------|------|------|
| `main/Kconfig.projbuild` | 修改 | 新增 `CONFIG_MZ73_LCD_ST7735P3_128X128` Kconfig 选项 |
| `config.h` | 修改 | 新增 ST7735P3 128×128 板级参数，所有 LCD 配置添加 `DISPLAY_RGB_ORDER` |
| `lcd_cmd.h` | 修改 | 新增 ST7735P3 22 条完整初始化寄存器命令 |
| `esp_lcd_st7735p3.c` | **新增** | 专用 ST7735P3 SPI 面板驱动 |
| `esp_lcd_st7735p3.h` | **新增** | 驱动头文件 |
| `mz73-s3-sm.cc` | 修改 | 使用 `esp_lcd_new_panel_st7735p3()` 替代 ST7789 驱动，ST7735P3 跳过 mirror/swap/invert |
| `pm_board_display.hpp` | 修改 | `lv_display_set_offset()` 移到 `esp_lv_adapter_start()` 之前 |

## 关键设计决策

### 1. 为什么不用 ST7789 驱动

最初尝试用 `esp_lcd_new_panel_st7789()` + 手动发自定义初始化命令的方式，有两个根本问题：

- **COLMOD 编码不同**：ST7789 用 `0x3A=0x55` 表示 16-bit，ST7735 用 `0x3A=0x05`
- **ST7789 驱动发 `0xB0` (RAMCTRL)**：ST7735 无此寄存器，可能导致异常

最终方案：参考 `esp_lcd_gc9d01` 写了一个精简的 ST7735P3 驱动（~260 行），直接处理正确的 COLMOD 编码和完整的 init 流程。

### 2. 分辨率必须是 128×128

ST7735 GRAM 物理尺寸为 **132 列 × 162 行**。160 列数据溢出 GRAM，导致横纹花屏。INI 文件中 CASET/RASET 也配置为 128×128。这是硬件限制，无法通过软件突破。

### 3. 初始化流程

```
esp_lcd_new_panel_st7735p3()   → 创建面板，设置 COLMOD=0x05, MADCTL
esp_lcd_panel_reset()           → HW 复位 (assert 10ms → release 120ms)
esp_lcd_panel_init()            → 依次发送 INI 的 22 条初始化命令
  ├── 0x11 SLPOUT + 120ms
  ├── 0xF0 Enable CMD2
  ├── 0xD6 NV memory
  ├── 0xB1-B4 Frame rate / Dot inversion
  ├── 0xC0-C5 Power / VCOM
  ├── 0xE0-E1 Gamma 2.2 (±)
  ├── 0x35 TE on
  ├── 0x3A COLMOD=0x05 (16-bit RGB565)
  ├── 0x36 MADCTL=0xC0 (MX=1, MY=1, RGB)
  └── 0x29 Display ON
```

## 遇到过的问题

| 问题 | 原因 | 修复 |
|------|------|------|
| Task watchdog 重启 | `lv_display_set_offset()` 在 LVGL 任务启动后调用 | 移到 `esp_lv_adapter_start()` 之前 |
| 完全不亮 | 复位函数 assert/release 顺序写反，屏幕一直被复位 | 修正为先 assert 再 release |
| 编译链接失败 | 新增 .c 文件未被 CMake GLOB 发现 | `idf.py reconfigure` |
| 160×160 横纹花屏 | 160 列 > ST7735 GRAM 132 列限制 | 改回 128×128 |

## 已解决：颜色不对（红蓝互换）= 双重字节交换

原"待解决"项"颜色不对"的真正根因（2026-07-20 定位）：

`esp_lcd_adapter` 的 `flush_default`（`ESP_LV_ADAPTER_DISPLAY_SPI_WITH_PSRAM_DEFAULT_CONFIG`
→ interface=OTHER, tear_avoid=NONE）在调用 `draw_bitmap` 前**已经**做了一次
`lv_draw_sw_rgb565_swap`。而专用驱动 `esp_lcd_st7735p3.c` 又硬编码 `swap_color_bytes=true`
再做一次软件交换 → **双重交换 = 等于没交换 = 线上低字节先 = ST7735 收到错字节序 = 红蓝互换**。

此前排查方向（MADCTL BGR/RGB、COLMOD 0x05/0x55、Gamma、SPI 时钟）全部无效，因为根因是
字节序而非颜色顺序——MADCTL 的 BGR 位无法修正高低字节颠倒。

**修复**：把 `swap_color_bytes` 改为跟随 `data_endian`（与 ESP-IDF ST7789 驱动一致）：
`swap_color_bytes = (data_endian == LCD_RGB_DATA_ENDIAN_LITTLE)`。`panel_config.data_endian=BIG`
→ `swap=false`，只由 `flush_default` 交换一次，字节序正确。

## 教训：不要用 ST7789 驱动 hack 驱动 ST7735

中途曾因"颜色不对"放弃专用驱动，改回 `esp_lcd_new_panel_st7789()` + SWRESET + 重发 ST7735
命令的 hack。该 hack 颜色对了（ST7789 不做软件交换，只 flush 交换一次），但 ST7789 init 发送
的 RAMCTRL(0xB0) 等命令破坏 ST7735 的 GRAM 寻址，导致**对角线拉伸 + 雪花**（SWRESET 未能
可靠修复）。专用驱动 + 修复双重交换才是正解：几何正确且颜色正确。

## 待解决

- 实机验证 offset (2,3) 是否与 Truly HE366-009T2BZC 可视区完全吻合（当前来自 INI，疑似正确）。

## 使用方法

```bash
idf.py menuconfig
# MZ73-S3-SM LCD Configuration → LCD Resolution → ST7735P3 128x128 (Truly 0.85")
idf.py build flash monitor
```
