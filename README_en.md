# MZ95-v1.0 · AI Voice Assistant Firmware (zuowei v2 board)

> A commercial fork of [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32). MZ95-v1.0 is the **zuowei v2** board product: ESP32-S3 + Wi-Fi/4G dual link + VB6824 offline voice DSP + 1.6" 160×160 round LCD, featuring **VPG emotion animations / boot animation**, BluFi provisioning and idle auto power-off. MIT licensed.

(English | [中文](README.md) | [日本語](README_ja.md))

> 📖 The Chinese [README.md](README.md) is the canonical, most detailed document (hardware pinout, architecture, build/release, animation pipeline). This page is a condensed English summary.

## Highlights

| Item | Spec |
|---|---|
| MCU | ESP32-S3, 16MB flash / 8MB PSRAM (OCT @80MHz) |
| Display | GC9D01N **160×160** SPI round LCD (driver: `firmware/zuowei_v2/mz95-v1.0/esp_lcd_gc9d01n.c`) |
| Voice | VB6824 offline DSP (wake word + AEC) over UART2, OPUS 16K/20ms |
| Network | Wi-Fi (BluFi provisioning) + ML307 4G Cat.1 (UART1), `DualNetworkBoard` |
| Input | Single-wire **3-key touch** (3-bit serial frame, see below) + BOOT button |
| Haptics | Vibration motor (GPIO14) |
| Power | DC/USB detect + `MCU_SLEEP` hard power-off, idle auto shutdown (5 min, battery only) |

## Key features

- **Emotions & boot animation** — animations use the in-house **VPG** format (header `magic 0xAABBCCDD / size / itemNum / fps:8|height:12|width:12`, then per-frame JPEGs). Playback uses the in-house `lv_vpg` widget (`components/app_pages/src/lv_vpg.c`), *not* GIF. `boot.vpg` is compiled into the app as `boot_vpg.c`, played once on `lv_layer_top()` at boot and removed automatically to reveal the emotion page (`pm_board_display.hpp:365`).
- **Emotion sets** — selectable at compile time (`EMOJI_SET_*` in `main/Kconfig.projbuild`): `set160_zw2`, `set160_zw2_l/_r`, `set160_lxh`, `set160_emo2` (**currently used**), `set240`.
- **Pages** — `components/page_manager` + `components/app_pages`; only 3 pages are registered: `ChatGif`, `ChatGifSec`, `WifiConfig`.
- **Provisioning** — BluFi (NimBLE) *and* AP mode with a **full-screen QR code** (`CONFIG_WIFI_CONFIG_SHOW_QRCODE=y`), AP SSID prefix `zuowei`.
- **Buttons** — click: toggle chat / stop alarm; 4 clicks within 10s of boot: switch Wi-Fi ⇄ 4G; 3 clicks: reset Wi-Fi.
- **Touch protocol** — one wire carries a 3-bit frame; each bit is encoded by the HIGH pulse width (**bit1 = 3ms high + 1ms low, bit0 = 1ms high + 3ms low**, threshold 2ms). key0 → 200ms vibration; key1/key2 unused on this board.
- **Auto shutdown** — `main/boards/common/auto_shutdown_timer.{cc,h}`; counts only in idle / AP-config / activating states, 300s timeout, battery-powered only, then pulls `MCU_SLEEP` low (deep-sleep fallback after 3s).
- **Others** — weather (Xinzhi API), alarm (`_common_v2/mcp/mcp_alarm.hpp`), device control over **MCP**, OTA via `https://xrobo.qiniuapi.com/v1/ota/`.

## Board code layout (important)

This repo does **not** use `CONFIG_BOARD_TYPE_*`. The board directory is external:

- `sdkconfig`: `CONFIG_BOARD_PATH="../../firmware/zuowei_v2/mz95-v1.0"`, `CONFIG_CUSTOM_BOARD_TYPE="mz95-v1.0"`
- `main/CMakeLists.txt:82` resolves it to `main/boards/../../firmware/zuowei_v2/mz95-v1.0`
- that directory has **no `CMakeLists.txt`**, so `*.c/*.cc` are collected by `GLOB` (`main/CMakeLists.txt:92`) — dropping a new board source file in needs no CMake change.

## Build & flash

ESP-IDF **v5.4+** (CI image `espressif/idf:release-v5.4`; v5.5.2 also verified).

```powershell
cd D:\mz95-v1.0
idf.py @firmware/zuowei_v2/mz95-v1.0/build.cfg build   # board defaults + target + fonts
idf.py -p COM124 flash monitor
```

`build.cfg` expands to `-DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32s3;firmware/zuowei_v2/mz95-v1.0/sdkconfig.defaults.board" -DIDF_TARGET=esp32s3` plus font macros. The board defaults file has the highest priority.

**`sdkconfig` is tracked in git on purpose** — board path, partition table, LVGL and BluFi switches live in it, so a fresh clone builds the exact same firmware. Do **not** `git rm --cached sdkconfig`.

Partition table `partitions/v2/16m_modify.csv`: `ota_0` 7MB @0x20000, `ota_1` 7MB @0x720000, `assets1` littlefs 0x1E0000 @0xE20000 (mounted at `/assets1`).

## Assets pipeline (GIF → VPG → C array)

```powershell
python gif_to_vpg.py input.gif out.vpg                      # GIF → VPG
python gif_to_vpg.py boot.vpg firmware/zuowei_v2/mz95-v1.0/boot_vpg.c boot_vpg   # VPG → C array
```

To add a new emotion: drop the generated `.c` into the selected `components/app_pages/assets/images/vpg/set*/` folder **and** add an entry to `s_emotion_map[]` in `components/app_pages/src/page_chat_gif.c` — a file alone is never used.

## Release packaging

```powershell
python create_merge_bin.py -v 1.9.1     # bootloader + partition table + app → build/release_v*_*/ (full/ota/elf)
```

## Known limitations

- NERTC (`components/nertc_sdk`, `nertc_wake_up`) exists but is disabled for this board; CMake only allows it on `mz73-s3-sm`.
- The BLE/HTTP online emotion-replacement path is not wired up yet (`app_init_ble_vpg()` has no caller).
- `VBAT_DET_GPIO` and the I2C pins are reserved but unused — no battery percentage display yet.
- `.github/workflows/build.yml` is still the upstream multi-board matrix and is not adapted to the external board directory.

## Credits & License

Based on [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) by [虾哥](https://github.com/78) and contributors. Released under the **MIT License** — see [LICENSE](LICENSE).
