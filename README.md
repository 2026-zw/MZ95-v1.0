# MZ95-v1.0 · 小智 AI 语音助手固件（zuowei v2 主板）

> 基于 [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) 的商用衍生固件。MZ95-v1.0 是 **zuowei v2 主板**产品：ESP32-S3 + Wi-Fi/4G 双模 + VB6824 离线语音芯片 + 1.6" 160×160 圆屏，带 **VPG 表情动画 / 开机动画**、BluFi 蓝牙配网、待机无操作自动关机。MIT 协议。

（中文 | [English](README_en.md) | [日本語](README_ja.md)）

---

## 1. 这是什么

一块板子一个仓库。本仓库只维护 **MZ95-v1.0** 这一款产品，代码结构：

- `main/` —— 小智通用框架（Application、协议、音频、显示、MCP、OTA…）
- `firmware/zuowei_v2/mz95-v1.0/` —— **本产品的板级代码**（外置板级目录，不在 `main/boards/` 里，见 §4.2）
- `components/` —— 自研组件（页面框架、VPG 表情、BluFi 配网、语音芯片驱动…）
- `firmware/_common_v2/` —— 多产品共用的资源/工具覆盖层（提示音、MCP 工具）

与上一代 [MZ73-S3-SM](../MZ73-S3-SM) 的关系：MZ95 复用了同一套「外置板级 + VPG 表情 + page_manager」架构，但**裁剪掉了 NERTC、舵机、摄像头**，换成单线三触摸键 + 震动马达 + 待机自动断电。

---

## 2. 硬件规格

| 项目 | 规格 |
|---|---|
| 主控 | ESP32-S3（16MB Flash / 8MB PSRAM OCT @80MHz） |
| 显示 | GC9D01N **160×160** SPI 圆屏，驱动 `firmware/zuowei_v2/mz95-v1.0/esp_lcd_gc9d01n.c` |
| 语音 | VB6824 离线语音 DSP（唤醒词 + AEC），UART2；编解码 OPUS 16K/20ms |
| 网络 | Wi-Fi（BluFi 配网） + ML307 4G Cat.1（UART1），`DualNetworkBoard` 双模可切 |
| 触摸 | **单线三键**（一根信号线编码 3 个按键，见 §3.6） |
| 震动 | 震动马达 MOTO1_EN（普通 GPIO 高低电平） |
| 电源 | DC/USB 插入检测（自动关机判断）、MCU_SLEEP 整机断电控制 |

引脚定义（`firmware/zuowei_v2/mz95-v1.0/config.h`）：

| 功能 | GPIO | 功能 | GPIO |
|---|---|---|---|
| BOOT 按键 | 0 | LCD 背光 BL | 17 |
| MCU_SLEEP（断电） | 1 | LCD CS | 47 |
| CODEC TX / RX | 2 / 3 | LCD CLK | 41 |
| 电池检测 VBAT_DET（预留） | 8 | LCD RESET | 48 |
| 震动马达 MOTO1_EN | 14 | LCD SDA(MOSI) | 40 |
| DC/USB 插入检测 | 16 | LCD DC | 39 |
| 触摸信号 TOUCH_TX | 21 | G-sensor I2C SCL/SDA（预留） | 46 / 45 |
| 4G RX / TX | 44 / 43 | | |

> `VBAT_DET_GPIO`、`I2C_SCL/SDA_GPIO` 在 `config.h` 中有定义但当前固件未使用（原理图预留）。

---

## 3. 主要功能

### 3.1 语音对话

唤醒词由 **VB6824 芯片本地识别**（不占用 ESP32 算力，`CONFIG_USE_AUDIO_PROCESSOR=n`），识别到后通过 UART2 上报，板级回调转成 `Application::WakeWordInvoke()`（`firmware/zuowei_v2/mz95-v1.0/mz95-v1.0.cc:436`）。另有语音命令 **"开始配网"** 可直接进配网模式。设备端 AEC 默认关闭（`CONFIG_USE_DEVICE_AEC=y` + `CONFIG_DEVICE_AEC_DEFAULT_OFF=y`）。

按键（BOOT/GPIO0，`mz95-v1.0.cc:189`）：

| 操作 | 行为 |
|---|---|
| 单击 | 停闹钟 →（配网中且已有 SSID 则重启）→ 切换对话状态 |
| 开机 10 秒内连按 4 次 | Wi-Fi ⇄ 4G 切换网络模式 |
| 连按 3 次 | 重置 Wi-Fi（仅 Wi-Fi 模式，跳转配网） |
| 连按 ≥5 次 | 检查自定义 OTA（需开启 `CONFIG_USE_CUSTOM_OTA`，当前未开） |

### 3.2 显示与 VPG 表情 ★

- **LVGL 9.4** + `espressif/esp_lvgl_adapter`，16ms tick，SPI 屏走 PSRAM 缓冲。
- 表情用自研 **VPG**（Video Page Graphics）格式：文件头 `magic 0xAABBCCDD / size / itemNum / fps:8|height:12|width:12`，之后是每帧 8 字节索引 + 逐帧 JPEG（**不是 GIF**；仓库里的 GIF 链路已归档到 `components/app_pages/bak/`、`gif_bak_backup/`，不参与编译）。
- 播放控件同样是**组件内自研**的 `lv_vpg`（`components/app_pages/src/lv_vpg.c`，以 `lv_image_class` 为基类，API：`lv_vpg_create` / `lv_vpg_set_src` / `lv_vpg_set_one_shot`）：自解析 VPG 头，按 `1000/fps` 定时逐帧解到 RGB565 缓冲后 `lv_image_set_src`；既支持内存中的 C 数组，也支持文件路径（用来播放下载下来的 `.vpg`）。
- **开机动画**：`boot.vpg` 由 `gif_to_vpg.py` 转成 C 数组 `firmware/zuowei_v2/mz95-v1.0/boot_vpg.c`，开机时以 `lv_vpg` 盖在 `lv_layer_top()` 上**只播一遍**，播完自动删除该层，露出下面的表情页；播放期间吃掉触摸，避免误触。时长由 VPG 头里的帧数/帧率算出来 +500ms 余量（`firmware/zuowei_v2/mz95-v1.0/pm_board_display.hpp:365`）。
- **表情集**（编译期只编一套，省 Flash）：开关在 `main/Kconfig.projbuild` 的 `EMOJI_SET` choice，`components/app_pages/CMakeLists.txt:4` 按配置只 GLOB 一套 `assets/images/vpg/set*/`。

  | 套装 | 分辨率 / 表情数 | 用途 |
  |---|---|---|
  | `set160_zw2` | 160×160 / 4（happy、sad、thinking、winking） | 160 屏默认套 |
  | `set160_zw2_l` / `set160_zw2_r` | 160×160 / 左右配对 | 仅双屏异表情（`MZ73_DUAL_LCD_LR_EMOJI`） |
  | `set160_lxh` | 160×160 / 5 | 双屏异表情时的副屏（LXH 画风） |
  | `set160_emo2` | 160×160 / 6（angry、listening、loving、neutral、sad、thinking） | **mz95-v1.0 当前使用** |
  | `set240` | 240×240 / 5 | 240 屏产品，本板不适用 |

  ⚠️ `sdkconfig.defaults.board` 里写的是 `CONFIG_EMOJI_SET_160_LXH=y`，而仓库当前提交的 `sdkconfig` 实际选的是 `CONFIG_EMOJI_SET_160_EMO2=y` —— **以 `sdkconfig` 为准**。
- **情绪派发**：`Application` 下发情绪 → `PmBoardDisplay::SetEmotion()` 广播 `APP_EVT_EMOTION_CHANGE` → `page_chat_gif.c` 查 `s_emotion_map[]` 切对应 VPG（未命中回落 `DEFAULT_EMOJI`）。
- **在线换表情（组件已就绪，固件入口尚未接线，见 §8）**：`components/ble_vpg_receiver`（BLE 推送 VPG）与 `components/vpg_http_download`（HTTP 下载 VPG），配合 `assets1`（littlefs，挂载点 `/assets1`）做资源落盘。
- 页面框架：`components/page_manager`（页面栈 + 生命周期回调 `pm_page_cbs_t`）+ `components/app_pages`（页面实现与注册）。当前注册的页面只有 **3 个**：`ChatGif`（主表情页）、`ChatGifSec`（副屏）、`WifiConfig`（配网/二维码页）；锁屏、设置、音乐播放、BLE 传输等页面已归档到 `components/app_pages/bak/`。
- 接线点：`PmBoardDisplay` 构造时 `pm_create()` → `app_pages_register_all()` → `app_toast_init()` → `pm_push(APP_PAGE_CHAT_GIF)`；`SetEmotion()` 把 AI 情绪广播成 `APP_EVT_EMOTION_CHANGE`，由表情页查表切 VPG（`firmware/zuowei_v2/mz95-v1.0/pm_board_display.hpp:142`、`:276`）。

### 3.3 配网

- **BluFi 蓝牙配网**：`CONFIG_USE_BLUFI_NET_CONFIGURING=y`，NimBLE + `components/cjs_blufi`，ATT MTU 提到 256（SSID 列表较长）。
- **AP 配网**：SSID 前缀 `zuowei`，屏幕**整屏显示二维码**（`CONFIG_WIFI_CONFIG_SHOW_QRCODE=y` + `components/app_pages/assets/images/qrcode/mz95qr.*`），不再显示 SSID 文字提示。
- 配网页与触摸/按键交互都会重置自动关机计时（避免配网途中被关机）。

### 3.4 待机自动关机

`main/boards/common/auto_shutdown_timer.{cc,h}` + 板级实现（`mz95-v1.0.cc:148`）：

- 只在 **idle / AP 配网 / 待激活** 状态计时，聆听、说话、升级等状态一律不计时；
- 超时阈值 `CONFIG_AUTO_SHUTDOWN_TIMEOUT_SECONDS=300`（5 分钟）；
- **仅电池供电时生效**：`CONFIG_AUTO_SHUTDOWN_BATTERY_ONLY=y`，DC/USB 插入（GPIO16 高）时不关机；
- 关机动作：拉低 `MCU_SLEEP`(GPIO1) 让硬件断电，3 秒未断电则兜底进 deep sleep；
- 任何用户操作（按键/触摸/唤醒词/配网页面请求/闹钟）都会 `NotifyUserActivity()` 重新计时。

### 3.5 天气 / 闹钟 / MCP

- 天气：`weather_service.cc` + `xinzhi_weather_api.c`（心知天气 API），在板级构造时 `Init()`（`mz95-v1.0.cc:399`）。
- 闹钟：`firmware/_common_v2/mcp/mcp_alarm.hpp`，按键单击可停止响铃。
- 设备控制走 **MCP**（`CONFIG_IOT_PROTOCOL_MCP=y`），另有 `mcp_aec_controller.hpp`、`mcp_ota_checker.hpp` 两个板级 MCP 扩展。

### 3.6 单线三触摸键的协议

`firmware/zuowei_v2/mz95-v1.0/mz_touch.c`：触摸板把 3 个按键编码成 **3 个 bit 的串行帧**，每 bit 用高电平时长区分——**bit1 = 3ms 高 + 1ms 低，bit0 = 1ms 高 + 3ms 低**，阈值为 2ms（中点）；GPIO 双边沿中断在 ISR 里测高电平宽度拼帧，`FRAME_BITS=3`，100ms 无新帧视为松手。当前映射：key0 → 震动 200ms（并重发唤醒词查询），key1/key2 在 MZ95 上无执行器（MZ73 上是左右手舵机）。

---

## 4. 软件架构

### 4.1 目录结构

```
├── main/                          小智通用框架
│   ├── application.cc             应用状态机 / 主事件循环
│   ├── protocols/                 MQTT、WebSocket、NERTC(仅 mz73) 协议
│   ├── display/                   LcdDisplay / LvglDisplay / OLED
│   ├── boards/common/             通用板级基类（wifi_board、dual_network_board、auto_shutdown_timer…）
│   └── CMakeLists.txt             板级目录解析 + 资源生成 + 字库
├── firmware/
│   ├── zuowei_v2/mz95-v1.0/       ★ 本产品板级代码（config.h / mz95-v1.0.cc / 显示 / 触摸 / 天气 / boot_vpg.c）
│   ├── zuowei_v2/mz73-s3-sm/      上一代产品板级代码（保留参考）
│   ├── _common_v2/assets_fix/     多语言提示音覆盖层 + MCP 工具
│   ├── release.py                 一条命令：build.cfg 编译 → merge-bin → 打 zip
│   └── project_gen.py             从模板复制新板卡目录
├── components/                    自研组件（见 §4.3）
├── create_merge_bin.py            发布用合并脚本（full / ota / elf）
├── gif_to_vpg.py                  GIF → VPG → C 数组工具
└── partitions/v2/16m_modify.csv   当前生效的分区表
```

### 4.2 板级代码怎么被编译进来（重要）

本仓库**不使用** `CONFIG_BOARD_TYPE_*` 那套上游多板卡机制，板级目录是"外置"的：

1. `sdkconfig` 里两个字符串决定板子：
   `CONFIG_BOARD_PATH="../../firmware/zuowei_v2/mz95-v1.0"`、`CONFIG_CUSTOM_BOARD_TYPE="mz95-v1.0"`
2. `main/CMakeLists.txt:82` 把 `CONFIG_BOARD_PATH` 拼成 `main/boards/../../firmware/zuowei_v2/mz95-v1.0`
3. 该目录**没有 `CMakeLists.txt`** → 走 `else` 分支，直接 `GLOB *.cc/*.c` 并加入 include 路径（`main/CMakeLists.txt:92`）。所以新增板级 `.c/.cc` 文件**无需改 CMake**，但 `boot_vpg.c` 这类素材也会一并编进 app。

### 4.3 自研组件

| 组件 | 作用 |
|---|---|
| `app_pages` | 页面接入与实现（主/副表情页 + 配网页 + 二维码）、**自研 `lv_vpg` 控件**、Toast、字库/图标资源 |
| `page_manager` | 页面注册与切换 |
| `ble_vpg_receiver` | 通过 BLE 接收 VPG 表情资源 |
| `vpg_http_download` | 通过 HTTP 下载 VPG 表情资源 |
| `cjs_blufi` | BluFi 蓝牙配网（`doit_blufi.cc` + 安全/存储） |
| `vb6824` | VB6824 语音芯片驱动与音频编解码 |
| `font` | LVGL 字库（`font_puhui_common_20_2_no_compress` 等） |
| `nertc_sdk` / `nertc_wake_up` | 网易云信 NERTC 预编译库（**当前板级关闭**，仅 mz73-s3-sm 启用） |
| `78__esp-ml307` | ML307 4G Cat.1 模组 AT 驱动 |
| `78__esp-opus-encoder` | OPUS 编码 |
| `78__esp-wifi-connect` | Wi-Fi 配网 AP/网页 |

> `third_party/blufi_app/` 是一个**独立的 BluFi 配网固件子工程**（自带 `main/`、`sdkconfig.defaults`、`partitions.csv`），不参与本固件构建。

### 4.4 依赖的官方/第三方组件

由 `main/idf_component.yml` 声明，首次 `idf.py build` 自动拉到 `managed_components/`（**该目录不入库**）：
`lvgl/lvgl ~9.4.0`、`espressif/esp_lvgl_adapter`、`espressif/esp_new_jpeg`、`espressif/esp_littlefs`、`espressif/esp-sr`、`espressif/esp_codec_dev`、`espressif/button` 等。

### 4.5 分区表

当前生效：`partitions/v2/16m_modify.csv`（sdkconfig、`sdkconfig.defaults.board`、`create_merge_bin.py` 三处一致）

```
nvs       0x9000     0x4000
otadata   0xd000     0x2000
phy_init  0xf000     0x1000
ota_0     0x20000    0x700000     (7MB)
ota_1     0x720000   0x700000     (7MB)
assets1   0xE20000   0x1E0000     littlefs，挂载到 /assets1（约 1.875MB）
```

> 因为表里**没有 `assets`(spiffs) 分区**，`main/CMakeLists.txt` 不会生成 `generated_assets.bin`；本产品的资源走 littlefs `/assets1` + 编译进 app 的 C 数组。

---

## 5. 编译与烧录

### 5.1 环境

- ESP-IDF **v5.4+**（CI 镜像 `espressif/idf:release-v5.4`；本地开发用 v5.5.2 也可）
- Windows / Linux 均可；Python 3.8+
- 首次构建需要联网拉取 `managed_components/`

### 5.2 一条命令编译（推荐）

板级参数放在 `build.cfg`（`idf.py @文件` 语法）：

```powershell
cd D:\mz95-v1.0
idf.py @firmware/zuowei_v2/mz95-v1.0/build.cfg build
```

它等价于：

```powershell
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32s3;firmware/zuowei_v2/mz95-v1.0/sdkconfig.defaults.board" `
       -DIDF_TARGET=esp32s3 `
       -DBUILTIN_TEXT_FONT=font_puhui_common_20_2_no_compress `
       -DBUILTIN_ICON_FONT=font_awesome_20_2 `
       build
```

配置优先级：`sdkconfig.defaults` → `sdkconfig.defaults.esp32s3` → **`sdkconfig.defaults.board`（板级，最高）**。三者只在 `sdkconfig` 不存在时用于生成它。

### 5.3 关于 sdkconfig（本仓库的重要内容）

**`sdkconfig` 已纳入版本控制**（`.gitignore` 中不再忽略它）。原因：

- 板型路径、`16m_modify` 分区表、LVGL 绘制参数、BluFi、AEC、OTA URL 等关键开关都在 `sdkconfig` 里，随仓库走才能保证"拉下来就能编译出同一份固件"；
- 新克隆**不需要**先跑一遍 `idf.py ... build` 生成配置，直接 `idf.py build` 就是 MZ95 的配置；
- ⚠️ 请勿执行 `git rm --cached sdkconfig`，也不要把 `sdkconfig` 加回 `.gitignore`。

### 5.4 烧录

```powershell
idf.py -p COM124 flash monitor          # 直接烧录
# 或先合并成单文件，再整片烧录
idf.py merge-bin                        # → build/merged-binary.bin
python -m esptool --chip esp32s3 -b 460800 write_flash `
  --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 build\merged-binary.bin
```

### 5.5 发布打包

```powershell
python create_merge_bin.py -v 1.9.1
```

该脚本硬编码当前分区表，把 **bootloader + 分区表 + `build/xiaozhi.bin`** 合并为 `build/merged-bin.bin`，再输出到 `build/release_v<版本>_<时间戳>/`（`*_full.bin` / `*_ota.bin` / `*.elf`）。当前分区表里没有 `blufi`/`assets`/`custom` 分区，这几项会自动跳过；根目录若存在 `config.bin` 则会作为 `custom` 一并打入。

也可以一条命令走完「编译 → merge-bin → 打包 zip」：

```powershell
python firmware/release.py firmware/zuowei_v2/mz95-v1.0
```

> 根目录 `打包文档.md` 描述的是**旧产品**（含 `blufi`+`assets`+`config` 分区、`--include-config` 参数）的流程，与当前脚本不符，仅作历史参考。
> CI（`.github/workflows/build.yml`）仍是上游那套「按 `main/boards/*/config.json` 列出变体」的矩阵流程，尚未适配本仓库的外置板级目录；本产品请按上面的 `build.cfg` 方式本地编译。

---

## 6. 表情 / 开机动画素材制作

`gif_to_vpg.py` 负责 `GIF → VPG → C 数组`：

```powershell
# 1) GIF → VPG（可选缩放、质量）
python gif_to_vpg.py <输入.gif> <输出.vpg> [变量名] [--width 160 --height 160 --quality 75]

# 2) VPG → C 数组（供 LVGL 直接引用）
python gif_to_vpg.py boot.vpg firmware/zuowei_v2/mz95-v1.0/boot_vpg.c boot_vpg
```

- 生成的 `.c` 里是一个 `lv_image_dsc_t`（如 `boot_vpg`），`pm_board_display.hpp` 以 `extern const lv_image_dsc_t boot_vpg;` 引用；
- 表情集素材放在 `components/app_pages/assets/images/vpg/set*/` 下，**`.vpg` 与 `.c` 成对保留**：`.c` = 该二进制的十六进制数组 + `const lv_image_dsc_t`（**编进固件的是 `.c`**），`.vpg` 是留档 / 在线替换用的源文件（部分套装的 `.vpg` 收在根目录 `160x160vpg*`、`240x240gif/` 等素材目录里）。
- **新增一个表情**：把生成的 `.c` 放进当前选中的套装目录（CMake `GLOB` 会自动编入），再到 `components/app_pages/src/page_chat_gif.c` 的 `s_emotion_map[]` 里加一条 extern + 映射 —— **只放文件不改映射表是不会被用到的**；
- **新增一整套表情**：还要改 `main/Kconfig.projbuild` 的 `EMOJI_SET` choice、`components/app_pages/CMakeLists.txt:4` 的 GLOB 分支，以及 `page_chat_gif.c` 的 extern / `DEFAULT_EMOJI`；双屏产品需同步 `page_chat_gif_sec.c`；
- `GLOB` 不感知新文件，改完让 CMake 重新配置一次（`idf.py reconfigure` 或直接 `idf.py build`）。

---

## 7. 与上游 xiaozhi-esp32 的关系

本项目是 [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)（MIT）的商用衍生固件，改动集中在：

- 外置板级目录机制（`CONFIG_BOARD_PATH`）与 `firmware/<vendor>/<product>/` 组织方式；
- 页面化 UI（`page_manager`/`app_pages`）与 VPG 表情/开机动画；
- VB6824 离线语音芯片、单线三触摸键、待机自动关机等产品化功能；
- 发布链路（`build.cfg` / `create_merge_bin.py` / `firmware/release.py`）。

---

## 8. 已知限制 / 待办

- **NERTC 未启用**：`components/nertc_sdk`、`components/nertc_wake_up`、`main/protocols/nertc_protocol.cc` 都还在仓库里，但本板级默认关闭（`# CONFIG_CONNECTION_TYPE_NERTC is not set`），且 CMake 只允许 `mz73-s3-sm` 启用（`main/CMakeLists.txt:105`）。
- **BLE 在线换表情入口未接线**：`components/ble_vpg_receiver` / `components/vpg_http_download` 组件已就绪，但 `app_init_ble_vpg()`（`components/app_pages/src/app_pages.c:4`）在当前固件里没有活跃调用者 —— 想换表情目前还得重新编译。
- **`config.h` 里部分引脚是预留**：`VBAT_DET_GPIO`(8)、`I2C_SCL/SDA_GPIO`(46/45) 有定义但固件未使用，因此**当前没有电量百分比显示**。
- **有"编进去但没人引用"的素材**：`components/app_pages/assets/images/png_*.c`、`font_qweather_icons` 等只被 `bak/` 或 mz73 板引用，仍会被 `GLOB` 编入，白占 Flash。
- **CI 未适配本产品**：`.github/workflows/build.yml` 仍是上游那套"按 `main/boards/*/config.json` 列变体"的矩阵流程，本产品请按 §5.2 的 `build.cfg` 方式编译。
- `sdkconfig.defaults.board` 与 `sdkconfig` 的表情集不一致（见 §3.2），后续统一时注意不要把 `sdkconfig` 弄丢（见 §5.3）。

---

## 9. 致谢 & License

- 上游框架：[78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)，感谢 [虾哥](https://github.com/78) 及社区贡献者。
- 本项目以 **MIT License** 发布，详见 [LICENSE](LICENSE)。
