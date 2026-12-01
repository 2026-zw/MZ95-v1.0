# mz95-v1.0 电源管理 & G sensor 设计说明

本文对应两份实现：

| 文件 | 作用 |
|---|---|
| `firmware/zuowei_v2/mz95-v1.0/mz95_power_manager.h/.cc` | 电池电压采样、外部电源判定、低压保护、电量日志 |
| `firmware/zuowei_v2/mz95-v1.0/sc7a20.h/.cc` | SC7A20 三轴加速度计驱动 |
| `firmware/zuowei_v2/mz95-v1.0/config.h` | 引脚/分压常数 |
| `main/Kconfig.projbuild` → `Power Management` / `G Sensor` / `Auto Shutdown` | 可调参数 |

---

## 一、硬件依据（doc/MZ95-_V1.0.pdf）

| 功能 | 电路 | 引脚 | 说明 |
|---|---|---|---|
| 外部电源插入 | `VBUS --R6(1K)--> DC/IN --R7(2K)--> GND` | GPIO16 (XTAL_32K_N) | 插着 DC/USB ≈ 3.3V 高；拔掉被 R7 拉到 0V |
| 电池电压采样 | `VCC(电池) --R19(5.1K)--> VBAT_DET --R20(10K)--> GND`，C30(104) 滤波 | GPIO8 = **ADC1_CH7** | 分压比 10/(5.1+10) = **0.6623**；4.2V → 2.78V，12dB 量程内不饱和 |
| 充电 IC | U9 = **LGS4056HDA-4.35**（恒压 4.35V） | — | CHRG/DONE 只接到独立电源 MCU(CA51M550S1A)，**ESP32 侧没有充电状态脚** |
| 电源锁存 | U3/U8 = CA51M550S1A 电源 MCU | MCU_SLEEP | 拉低 MCU_SLEEP(GPIO1) = 整机断电 |
| 加速度计 | U1 = **SC7A20**/2*2/LGA12（寄存器兼容 LIS2DH/LIS3DH） | SDX→GPIO45(SDA)、SCX→GPIO46(SCL) | **样机 U1 未贴片（已确认）**；下一版贴片前必须先改 pin10(CS) 接高、pin1(SDO) 下拉。SDA/SCL 已有外部 10K 上拉(R31/R33)。详见 3.3 |

**没有充电状态脚的后果**：固件用「DC_IN 是否插入」当作「外接电源/正在充电」的判据。
拔掉 DC 后，如果电压还在上升，那只是电池回弹，不会误判为充电。

分压电路的原理图截图（从 `doc/MZ95-_V1.0.pdf` 裁出来的那一块）：

![VBAT_DET 分压电路](vbat_det_divider.png)

左侧 `Q2 2301` 是受 `VCC_EN` 控制的 P-MOS 负载开关，所以采样点 VCC ≈ 电芯电压（差一个导通压降）。

---

## 二、电源管理设计

### 2.1 采样链

```
1 Hz esp_timer
   └─ adc_oneshot_read(ADC1_CH7)                  raw(12bit)
        └─ adc_cali_curve_fitting → pin_mv         引脚电压 mV
             └─ ×(R19+R20)/R20 = ×1.51            电池电压 mV（瞬时）
                  └─ 8 点滑动平均（≈8 秒）         平均电池电压
                       └─ 曲线插值                 电量 %
```

* **曲线校准**：`adc_cali_create_scheme_curve_fitting`（S3 支持），把 raw 直接换成 mV，消除片间误差；
  创建失败则退化成 `raw*3100/4095` 并打 warning。
* **滑动平均**：8 点环形缓冲，抑制放音时的瞬时压降，避免电量数字乱跳。
* **充电补偿**：插着 DC/USB 时，充电电流会把端电压抬高约 50mV（实测）。显示电量使用**逐样本补偿后的
  独立平均窗口**：每一帧先减 `kChargingMvCompensation` 再进 8 点平均，插拔瞬间补偿与平均严格同步，
  短插几秒再拔也不会"先涨后降"；原始电压窗口仍用于日志、低压保护和满电标定。
* **饱和检测**：`raw >= 4095` 打 warning（分压电阻焊错/短路）。
* **可信区间**：平均电压不在 **2000~4600mV** 时判定为 `INVALID`，日志打 `INVALID` 并且
  **电量显示为 `--`、绝不触发低压保护**。这条是为了区分「真的没电」和「没接电池/分压没焊/走线断」。

### 2.2 电量曲线

曲线用「满充电压的千分比」表达，按 1000 = 满充电压等比缩放，所以整体换电芯不用改代码：

| 千分比 | 4.20V 电芯 | 4.35V 电芯 | 电量 |
|---|---|---|---|
| 714‰ | 3.00V | 3.11V | 0% |
| 845‰ | 3.55V | 3.68V | 20% |
| 881‰ | 3.70V | 3.83V | 40% |
| 917‰ | 3.85V | 3.99V | 60% |
| 952‰ | 4.00V | 4.14V | 80% |
| 1000‰ | 4.20V | 4.35V | 100% |

中间线性插值，两端 clamp。

**满充电压由 menuconfig 选**（`Battery full-charge voltage`）：
默认 **4.35V**，因为板载充电 IC 型号就是 LGS4056HDA-**4.35**。如果实测充满只到 4.2V
（电芯是普通 4.2V 电芯），改成 4.20V。

### 2.2.1 充电满电自动标定

充电时（DC/USB 插入）连续 **5 分钟**电量增长不超过 **3%**，且电压已经接近满充平台，
判定为充满：

1. 当前平均电池电压作为新的 **100% 锚点**；
2. 用这个锚点重新等比缩放整条「ADC 电压 → 百分比」曲线；
3. 当前电量立即显示为 **100%**；
4. 标定值保存到 NVS：命名空间 `battery`，键 **`full_mv2`**，下次开机继续使用；
5. 拔掉外部电源后解除“满电锁定”，下次充电重新判定。

为避免把充电异常误判成满电，平台电压**必须至少是满充电压 - 100mV（4.35V → 4.25V）**；
从 NVS 读回旧锚点时也只接受 **≥4.2V** 的值。旧固件把锚点标低到 3.95V 也写在
`battery/full_mv`，本版改用新键 `full_mv2`，**存量设备升级后旧值自动作废**，回到 4.35V。

电量插值结果强制限制在 **1% ~ 100%**，即使电压低于曲线最低锚点也是 1%，不再出现 0%。
这个百分比只用于内部阈值判断与日志/设备状态问答，**界面不再显示数字**，只显示 4 格分格电量
（25/50/75/100，见 2.5）。

### 2.3 低压保护（过放保护）

```
条件全部成立才计数：
  低压保护已使能
  采样 VALID（2000~4600mV）
  当前是电池供电（没插 DC/USB）
  平均电压 < BATTERY_LOW_VOLTAGE_MV（mz95-v1.0 板级默认 3650mV）
连续满足 BATTERY_LOW_VOLTAGE_SECONDS（mz95-v1.0 板级默认 5）秒
  → 打 ERROR 日志 → 回调板级 PowerOff()（拉低 MCU_SLEEP 整机断电）
```

* 5 秒去抖是防「大音量瞬间压降」误触发（输入本身已经是 8 点平均）；
  期间每秒打一条 `low battery ... N/5 s before power off`。
* 电压回升到阈值以上会打 `battery recovered` 并清零计数。
* 插着 DC/USB 时完全不判。
* 想关掉：menuconfig → `Protect battery from over-discharge`。
* **注意**：采样点在 VCC 上（经过 Q2 这颗 P-MOS 负载开关），比电芯端低几十 mV。
* **3650mV 是「低于 25% 关机」之外的电压兜底**：正确曲线下 25% ≈ 3.72V，
  正常时先由 25% 触发；一旦百分比被算高，这条硬线保证不会出现
  「显示有电却带载开不了机」。

### 2.4 日志

每 `CONFIG_POWER_LOG_INTERVAL_SECONDS`（默认 **10 秒**）一条，tag = `Mz95Power`：

```
I (45120) Mz95Power: [periodic] battery: raw=2011 pin=1658mV vbat=4084mV(avg of 8, now 4091mV) level=74% full=4350mV src=battery (discharging)
I (55120) Mz95Power: [periodic] battery: raw=1533 pin=2531mV vbat=3822mV(avg of 8, now 3810mV) level=57% full=4350mV src=DC/USB (charging/external power)
W (60120) Mz95Power: [periodic] battery: raw=1150 pin=948mV vbat=2367mV INVALID (expect 2000~4600mV) level=-- src=battery — 检查 R19/R20 分压与 VBAT_DET 走线
W (62120) Mz95Power: low battery 3642mV (threshold 3650mV): 3/5 s before power off
E (69120) Mz95Power: battery 3635mV below 3650mV for 5s, protecting cell -> power off now
```

开机额外打一条 `[boot]`，不用等 10 秒。
启动时还有两条硬件自检：

```
I Mz95Power: battery sense: VBAT_DET=ADC1_CH7, divider 5.1K/10.0K -> ratio 0.6623, full=4350mV, ext-power pin=GPIO16
I Mz95Power: power source at boot: battery (GPIO16 level=0)
```

### 2.5 与其它模块的关系

| 使用方 | 接口 | 效果 |
|---|---|---|
| 无操作自动关机（`AutoShutdownTimer`） | `IsDcInPowered()` → `PowerManager::IsExternalPower()` | 「只在电池供电时关机」的判据统一到一处，实时读电平不缓存 |
| 电量界面 | `PmBoardDisplay::PostBatteryStatus()` | **不再显示精确百分比**，分格规则：**≤25%→1 格**、26~50%→2 格、51~75%→3 格、**76~100%→4 格**（`PercentToBarLevel()`，4 格全用；只有 0/无效读数才全空）。插着 DC/USB 时**常驻显示**（电量跨档才重绘），**聆听/说话/配网时自动让出屏幕**（`SetBatteryOverlaySuppressed()`），回到空闲再显示。电池图标本身用 LVGL 图元画（外框 `charging_body_` + 正极 `charging_tip_` ），格数直接填在外框内部（`charging_bars_[4]`），**不依赖图片素材**，几何尺寸集中在 `kBat*` 常量 |
| 低电提示音/倒计时 | `OnBatterySample()` | 电池供电且 **≤25%**：显示 1 格 → 先播 `low_battery_shutdown.ogg` → 顶层 toast 倒计时 **10 秒**（每秒更新）→ 期间插线则取消；超时 → 记 `lb_off` 并断电 |
| 开机低电量 | `Mz95V1Board::OnAudioServiceReady()` | 开机检查 **≤25%** 时同样进入 10 秒倒计时（不再直接关机），继续正常启动，方便插线取消 |
| MCP 设备状态 `battery.level/charging` | `Board::GetBatteryLevel()`（`WifiBoard::GetDeviceStatusJson` 走 `Board::GetInstance()`） | 仍上报 1~100 的百分比（只用于问答/日志，不参与界面显示） |
| 低压保护 | `OnLowVoltageShutdown()` | 也先走低电量告警 + 语音流程，避免直接黑屏断电 |

### 2.5.1 低电量关机后「插充电线不自动开机」

电源 MCU（CA51M550S1A）在插入 DC/USB 时会自己给整机上电，ESP32 侧改不了 MCU 的行为，
所以改成「上电后判断这次是不是用户按的电源键」：

```
低电量关机前：NVS 写入 power/lb_off = 1
下次上电（板级构造函数最前面、初始化显示和音频之前）：
  lb_off == 0                      → 正常开机
  lb_off == 1 且 2.5s 内检测到按键  → 手动开机：清 lb_off，正常开机
  lb_off == 1 且没有按键            → 充电线自动上电：MCU_SLEEP(GPIO1) 拉低保持关机
                                       （MCU 没断电时会继续轮询电源键，按下即恢复开机）
```

* 电源键与 BOOT 键是同一个键（GPIO0，低有效），手动开机时按键通常还按着，
  2.5 s 窗口是为了兜住「短按后马上松手」的情况。
* 只有低电量关机（含低压保护）会置位；无操作自动关机、长按关机不受影响。
* 该判断在显示/音频初始化之前，所以「不自动开机」时不会闪现开机动画或播开机音。
* 调试/烧录时如果设备一直停在「保持关机」，开机瞬间按住电源键（或先手动开机一次）即可，
  标志会在手动开机时清掉；`idf.py erase-flash` 也会清掉。

### 2.6 待办 / 可继续做的

1. **充电中/充满的区分**：目前只有「插着 DC/USB」这一个信息，无法区分「正在充」和「已充满」。
   要区分需要从电源 MCU(CA51M550S1A) 拿 CDOK/CHRG，属于硬件改动。
2. **充电时电量会偏高**（充电电压抬升），所以分格电量在插着 DC 时仅供参考。
3. 采样点建议实测标定一次：拿万用表量电芯正负极，和日志里的 `vbat` 对比，
   差得多就微调 `CONFIG_BATTERY_FULL_MV` 或 `config.h` 里的分压电阻值。

---

## 三、G sensor（SC7A20）

### 3.1 初始化流程（同厂 mz88-xn-s3 的一比一复刻）

```
InitializeGSensor()                    i2c_new_master_bus(I2C_NUM_1, GPIO45/46, 400kHz,
  │                                      glitch_ignore_cnt=7, 内部上拉开)
  ├─ i2c_master_probe 扫 0x08~0x77（诊断用，打印找到的地址）
  ├─ new Sc7a20(bus, 0x18)  → 失败则 new Sc7a20(bus, 0x19)（SDO 决定地址）
  │    └─ Sc7a20::Initialize()
  │         ├─ 读 WHO_AM_I(0x0F)，必须 == 0x11，否则判失败
  │         ├─ CTRL_REG1(0x20) = 0x57   100Hz / XYZ 全开
  │         ├─ CTRL_REG4(0x23) = 0x08   HR=1(12bit) + 满量程 ±2g
  │         └─ vTaskDelay(100ms) 等第一帧数据就绪
  └─ 起 CONFIG_GSENSOR_LOG_INTERVAL_SECONDS 周期定时器 → LogGSensor()
```

驱动 `sc7a20.h/.cc` 与 `D:\mz83-klxj-s3\main\boards\common\sc7a20.*` 逐行一致（唯一差异是日志字符串
里的 `50Hz`→`100Hz`）；初始化流程与 `Mz88XnS3Board::InitializeSc7a20()` 一致（唯一差异：参考实现后面接
摇晃检测，本工程按需求只做周期打印）。

任一步失败都会 `delete` 对象、指针置空并打 `SC7A20 init failed, sensor not found`，**不影响其它功能**
（`sc7a20_ == nullptr` 时定时器回调直接返回）。

### 3.2 读数与日志

* 量程 **±2g**、灵敏度 **1 mg/LSB**、ODR **100Hz**、HR 12bit（由 `CTRL_REG4=0x08` 决定）。
* 读 `STATUS(0x27)`，`ZYXDA`(bit3) 置位后连读 6 字节（0x28 起，子地址 `|0x80` 自增）；数据左对齐 12bit，
  右移 4 位后按补码还原符号（`Complement12Bit()`，与参考实现逐字一致）。
* 每 `CONFIG_GSENSOR_LOG_INTERVAL_SECONDS`（默认 **3 秒**）一条，tag = `Mz95V1Board`：

```
I (12345) Mz95V1Board: GSensor: X=+0.012g Y=-0.006g Z=+0.998g G=1.001g
```

* 合加速度 `G` 静止时应≈1.00g：这是判断方向/零偏/焊接是否正常最快的办法
  （≈0g → 芯片没数据；≈2g → 量程或解析不对）。
* 开机先打一条，不用等 3 秒；读失败（无新数据 / I2C 无应答）时打
  `SC7A20: read failed (no new data, or no ACK on I2C)`。

### 3.3 已结案：样机 **U1 未贴片**；CS/SDO 脚位问题留给下一版

> **结论（用户核对实物确认）**：样机上的 **U1(SC7A20) 根本没有贴**。
> 这一个事实解释了此前全部异常：
> * R31/R33（SDA/SCL 的 10K 上拉）**是贴了的** → 总线电气"看着完好"（idle 读到高、GPIO 能拉低），
>   但总线上没有任何器件 → **所有地址、所有引脚组合都不应答**；
> * 两块样机表现完全一致（同一批都没贴）；
> * 换成 QMI8658 + espp 驱动同样只有 NACK；
> * 日志里那个 `WHO_AM_I=0x15` 是**失败事务从 RX FIFO 捞到的残留字节**，不是芯片数据
>   （一个 I2C 器件不可能在两个地址返回同一个 ID，当时就该排除它）。
>
> **固件侧不需要为"芯片不存在"做任何修改**：当前版本就是同厂验证过的那套，
> 贴片 + 修好下面两点之后，直接烧现在这版就能出 `GSensor: X=.. Y=.. Z=.. G=..`。
>
> **⚠ 下一版贴片前必须先改的两点**（否则贴上去照样读不到）：
> 1. **pin10(CS)**：现在悬空、无网络标号，而 **pin11(NC) 反而接到了 VDD3V3**。
>    SC7A20 要求 I2C 模式 CS 接高 → 应把拉高改到 **pin10**（10K 上拉到 VDD3V3）。
> 2. **pin1(SDO)**：现在悬空 → 地址不确定。建议**下拉到 GND**，把地址固定成 **0x18**
>    （第三方能跑的参考设计就是这么接的；我们的代码 0x18/0x19 都会试，但固定住更稳）。

以下为结案前的分析过程，保留备查。

**现象**：开机日志 `I2C scan ... no device answered (0x08~0x77)`（三种总线配置都试过），
`idle-level check` 显示外部上拉正常 → **GPIO 侧已排除，问题在芯片侧**。

**疑点**：`doc/MZ95-_V1.0.pdf` 里 U1 的 **CSB(pin10) 只画了引脚桩，没有任何走线**（用 PyMuPDF 把原理图的
矢量线段取出来做连通性追踪，pin10 的网络节点数 = 2，也就是只有它自己那根引脚线；而 pin8/pin9 追踪到
GND、pin7 追踪到 VDD3V3+C1，对比非常明确）。

**但手册自己前后矛盾，所以这条不能定案**：

| 出处 | 说法 |
|---|---|
| SC7A20 数据手册 Rev1.3 §10 正文 | "To use I2C interface, **CS signal must be tied high** (i.e connected to VDDIO)" |
| 同一份手册 PIN DESCRIPTION 表 "Connection mode" 列 | pin10 CS 在 **I²C 模式下的接法写的是 "NC"**（不接） |
| 厂家应用手册（SC7660/SC7A30E/SC7A20 应用说明书 v0.2）§7.4 | "测试实验的硬件连接：采用**四线**连接测试，即 **VCC、GND、SDA、SCL**" —— 厂家自己的测试也没接 CS |

**追加证据：第三方可运行参考设计** —— `https://github.com/18252041625/SC7A20`
（Arduino/PlatformIO，附带**逻辑分析仪抓包**与**接线图**；作者原话："网上查到的芯片地址都不对，
应该是 0x18，可以看我下面用逻辑分析仪抓取到的数据包，只有 0x18 才返回 ACK"）。它的接线图是：

| U1 引脚 | 参考设计（实测能跑） | 我们的 MZ95（原理图渲染复核） |
|---|---|---|
| 1 SDO | **接 GND** → 地址 **0x18** | 悬空（只有引脚桩、无网络标号） |
| 10 CS | **接 VDD**（I²C 模式必须拉高） | **悬空**（只有引脚桩、无网络标号） |
| 11 NC | 不接（本来就是 NC） | **接到了 VDD3V3** ⚠️ |
| 2 SDX / 12 SCX | SDA / SCL + 上拉 | I2C_SDA / I2C_SCL + R31/R33 10K 上拉 |
| 3 VDIO / 7 VDD | 供电 + 去耦 | VDD3V3 + C1/C2 去耦 |

它的抓包内容：`Address write: 18 W → A`、`Data write: A8`(=0x28|0x80 自增)、`Sr`、
`Address read: 18 R → A`、6 字节数据**全部 ACK** —— 报文与我们的驱动逐字节一致，
**说明只要 CS 是高的，这颗芯片立刻就 ACK**。

两张图放一起对比（左=参考设计，右=我们的板子）：

| 参考设计（能跑，SDO→GND / CS→VDD / pin11 不接） | 我们的 MZ95（CSB 悬空 / pin11 接 VDD3V3） |
|---|---|
| ![参考设计接线图](sc7a20_ref_wiring.png) | ![MZ95 G sensor 原理图](u1_g_sensor_sch.png) |

（右图由 `MZ95-_V1.0.pdf` 矢量渲染，可见 pin10 那根线出去没有任何网络标号，
pin11 的竖线则直接连到上方的 `VDD3V3`。）

**这一条把"CSB 悬空"推回第一嫌疑人**，理由：

1. 三方来源里两方（数据手册 §10 正文、上述能跑的接线图）都要求 CS 接高；
2. 我们板子上多了一个"像脚位搞错"的痕迹：设计者**把 pin11(NC) 接到了 VDD3V3**，
   而真正该拉高的 **pin10(CSB) 反而空着** —— 这不是"故意不接 CS"，而是"想拉高、拉错了脚"；
3. **只有这一条能同时解释全部现象**：总线电气完好（外部上拉在、GPIO 能拉低、地址全扫无应答），
   却没有任何器件应答 —— 芯片若因 CS 为低进了 SPI 模式，就是对 I2C 完全聋的。
   （厂家应用手册 §7.4 那份"四线 VCC/GND/SDA/SCL"测试是厂家自己的模块，CS 悬空时的实际电平未知，
   不能直接用来证明本板没问题。）

**结论**：CSB 悬空 = **目前最可疑的根因**，但仍需实测确认（pin10 是 2×2mm LGA12 的底部焊盘，不好直接量）。

**顺带记录（已回退）**：这轮为解决该问题还试过"改用 MZ79 的 QMI8658 + espp 驱动"（地址 0x6B/0x6A，
初始化 1:1 复刻、连库一起搬成 6 个本地组件）。日志里出现的 `ESP_ERR_INVALID_STATE` 是 IDF v5.5 新 I2C
驱动对**从机不应答(NACK)** 的返回码（见 `i2c_master.c:590` 收到 NACK 时故意不置 DONE、`:709` 因此返回
`ESP_ERR_INVALID_STATE`；同一个事件用 `i2c_master_probe()` 就报 `ESP_ERR_NOT_FOUND`，见 `:1379`），
**不是软件用法错误**。换型号同样读不到 → 故障在芯片侧。现已**全部回退到 SC7A20**（6 个本地组件已删除）。

**决定性测量：量 U1 pin10(CS) 对 GND 的电压。**

| 量到的值 | 结论 | 处理 |
|---|---|---|
| ≈3.3V | 内部有上拉，I2C 模式正常 | CS 没问题，继续查"是否贴片/供电/走线通断" |
| ≈0V | 悬空被拉低，芯片进了 SPI 模式 | 在 pin10 与 VDD3V3 之间补一颗 10K 上拉 |
| 1~2V | 悬空不定态 | 同上，补 10K 上拉 |

**引脚网表（原理图实测追踪结果）**：

| U1 引脚 | 网络 | 结论 |
|---|---|---|
| 1 SDO | 悬空（只有一段引脚桩） | 地址不确定；第三方能跑的板子是**接 GND → 0x18**。建议新版补下拉 |
| 2 SDX | I2C_SDA → GPIO45 | 正常 |
| 3 VDIO | VDD3V3（C2 104 滤波） | 正常 |
| 4 NC | 引出后接 GND | 正常 |
| 7 VDD | VDD3V3（C1 104） | 正常 |
| 8 GNDIO / 9 GND | 共接 GND | 正常 |
| 10 CSB | **悬空** | ⚠️ **首要嫌疑**，见上 |
| 11 NC | **接到 VDD3V3** | ⚠️ 本该接高的是 pin10，疑似脚位搞错 |
| 12 SCX | I2C_SCL → GPIO46 | 正常 |

**硬件排查顺序（都是板上能直接量的点）**：

1. U1(SC7A20, 2×2mm LGA12) 是否贴片/虚焊？量 VDD(pin7)/VDIO(pin3) 是否 3.3V；
2. 通断：GPIO45 ↔ U1 pin2(SDX)、GPIO46 ↔ U1 pin12(SCX)
   —— **上拉电阻在 ESP32 这一侧，所以线断了 `idle-level check` 也会读到高，必须量通断**；
3. **pin10(CSB) 对 GND 的电压 —— 现在最该量的一点**（≈0V/1~2V ⇒ 芯片大概率在 SPI 模式）。
   pin10 是 LGA 底部焊盘、不好下探针时的替代办法：拿一块**未贴片的空闲 PCB**，
   量 pin10 焊盘对其它任何网络的通断（预期全不通 = 悬空，即可确认上面的复核结论）；
4. **修法（硬件）**：在 **pin10 与 pin11 之间补一颗 10K/0Ω**（pin11 已经是 VDD3V3，两脚是同一排相邻焊盘）；
   新版 PCB 直接把 CS 改到 pin10 并下拉 SDO 到 GND。

**固件侧无法规避**（CSB 没连到任何 MCU 引脚）。固件能做的补偿只有：开机先扫 0x08~0x77 全地址，
再依次尝试 0x18 / 0x19 两个地址，失败时把结论打进日志。

### 3.4 厂家应用手册交叉验证（驱动配置全部核对通过）

`SC7660-SC7A30E-SC7A20内部功能应用说明书_0.2.pdf`（杭州士兰，混合信号技术部）虽然不涉及 CS 引脚，
但把驱动里所有关键假设都验证了一遍：

| 手册出处 | 内容 | 驱动实现 | 结论 |
|---|---|---|---|
| §1 表1 操作模式选择 | Normal mode：`CTRL_REG1[3] LPen = 0`、`CTRL_REG4[3] HR = 1` | `CTRL_REG1=0x57`（LPen=0）、`CTRL_REG4=0x98`（HR=1） | ✓ 就是 Normal + 高分辨率 |
| §1 表2 数据输出速率 | `ODR3..0 = 0101` → **100 Hz** | `CTRL_REG1` 的 ODR 字段 = 0101 | ✓ |
| §2.3 BDU | "将 BDU 置 1 是为了使三轴数据不能自动连续更新，直至某轴高位和低位数据都被读取" | `CTRL_REG4` BDU(bit7) = 1 | ✓ |
| §2.4 数据解析 | 高地位合并后再强制转有符号整型；`CTRL_REG4` BLE=0 为 Little Endian（低字节在低地址） | `(buf[1]<<8 \| buf[0])`，写 `CTRL_REG4` 时 BLE=0 | ✓ |
| **§2.4 表3 数据输出高低位与 BLE 关系（FS=2g）** | **350 mg → 0x15E0、−350 mg → 0xEA20、−1 g → 0xC000** | 读出来 `>>4`（12bit 左对齐） | ✓ `0x15E0>>4 = 350`、`0xEA20>>4 = −350`、`0xC000>>4 = −1024` 全部对上 |
| §2.5 表4 机械特性 | `FS = 01` → ±4.0 g，灵敏度 **2 mg/digit** | `Range::k4G`，`sensitivity_mg() = 2.0` | ✓ |
| §2.1/2.2 读数据流程 | 建议先查 `STATUS_REG(0x27)` 的 ZYXDA 再取数 | `Sc7a20::Read()` 先轮询 STATUS(0x27) bit3 | ✓ |

> 表3 里 `+1 g` 那一行印的是 `28h=00h, 29h=04h`（=0x0400），按左对齐应该是 `0x4000`——
> 这是手册的排版笔误（数字写颠倒了），因为同一张表里 −1 g = `0xC000`、±350 mg 那两行都严格符合
> "左对齐 ÷16 = digit 数"。所以 `>>4` 是对的。

**新增自检**：`Sc7a20::Init()` 末尾会做一次数据对齐自检——用"静止时合加速度必须是 1g"这条物理事实，
比较"右移 4 位"和"不移位"两种解释哪个更接近 1g（±4g 档下两者相差 16 倍：约 8000 vs 500），
不依赖摆放姿态（用合加速度）。日志形如：

```
I Sc7a20: data alignment: raw|a|=7980 -> left-justified 0.998g / right-justified 15.960g => using 12bit left-justified (shift 4)
```

### 3.5 决定性旁证：厂家自己就有一份 SC7A20 驱动（同引脚、同协议）

在另一棵厂家工程里找到了现成的实现：

```
D:\LINGGE-Gateway\zw-mayi-perlume-s3-main\main\boards\common\sc7a20.cc  (104 行)
    └─ 使用者：firmware\zuowei_v2\{mz73-s3-sm, mz83-klxj-s3-v1.0, mz83-klxj-s3-v1.1, mz88-xn-s3}
```

**三块兄弟板的 `config.h` 写的是和 mz95 一模一样的引脚**：

```c
// ---- SC7A20 三轴加速度传感器 ----
#define I2C_SDA_GPIO GPIO_NUM_45
#define I2C_SCL_GPIO GPIO_NUM_46
```

而且和本项目的实现逐项一致：

| 项 | 厂家实现 | 本项目 |
|---|---|---|
| I2C 引脚 | SDA=45 / SCL=46 | 同 |
| 地址 | 先试 **0x18**，失败再试 0x19 | 先探 0x19 再探 0x18（两个都试，等价） |
| 速率 | 400 kHz | 400 kHz（失败降 100 kHz） |
| 多字节读 | `reg \| 0x80` | 同 |
| CTRL_REG1 | **0x57** = 100Hz + XYZ 全开 | 同 |
| CTRL_REG4 | 0x08（HR=1、±2g、BDU=0） | 0x98（HR=1、±4g、BDU=1，更稳） |
| 取数前 | 读 STATUS(0x27) 判 ZYXDA(bit3) | 同 |
| 数据解析 | `(msb<<8\|lsb) >> 4`（12bit 左对齐） | 同 |

> **勘误**：本文档早先版本说厂家那份 `Complement12Bit()` 的符号扩展有 bug（−350mg 会算成 −1374），
> **那是我的计算错误**。把 12bit 全空间（−2048..2047）逐个跟算术右移比对后确认：
> **4095 个值两版完全一致**（含 350mg / −350mg / −1g 三组实测值），唯一差异是 `v = −2048`
> （寄存器 0x8000，负满量程点，削顶边界，实际读数碰不到）。厂家实现是对的。
> 现在本项目就是**逐字照抄**厂家那份，不做任何改动。

**结论**：引脚、地址、速率、寄存器配置、数据解析——软件侧每一项都有厂家代码背书，
而且厂家在 mz73/mz83/mz88 上用这套跑通过。**mz95 的 I2C 不通，只能是板子的问题。**

**并且**：LINGGE 那棵树里的板子是 `mz42-djxj-s3 / mz73-s3-sm / mz83-klxj-s3-v1.0 /
mz83-klxj-s3-v1.1 / mz88-xn-s3`，**没有 mz95**。也就是说 mz95 的 config.h 里那两行 I2C 定义
是从兄弟板抄过来的，**mz95 的 G sensor 这条路厂家从来没有实现/验证过** —— 这就解释了为什么
"原理图上画了、代码里也像是有的，但就是不通"。

#### 3.5.1 铁证：mz88-xn-s3 是「拿真机调过」的

`D:\mz83-klxj-s3\firmware\zuowei_v2\mz88-xn-s3\mz88_xn_s3.cc` 里有这样的注释：

> 电机转动期间电机的震动/噪声会干扰 I2C 总线，且传感器数据无意义，跳过采样可避免
> **I2C 中断被电机 EMI 卡死（Interrupt WDT timeout）**。
>
> **实测**：单次摇晃触发 5s，停转恢复瞬间 delta=|静止-旧峰值|>0.8 又触发，变成 10s。

只有拿着**能正常出数的芯片**反复调试，才写得出这种注释。也就是说：
**同一颗 SC7A20、同样 SDA=GPIO45 / SCL=GPIO46、同样先 0x18 再 0x19、
同样 `CTRL_REG1=0x57`，在兄弟板上是通的。**

而且 mz88-xn-s3 的 `VBAT_DET_GPIO = 8`、`MCU_SLEEP_GPIO = 1` **和 mz95 完全一样**
（连电源管理那套引脚都是同一份），说明 mz95 就是照这块板做的。

**唯一差异：它用 `i2c_bus_config.i2c_port = I2C_NUM_1`**（mz73/mz83 也都是 `I2C_NUM_1`；
`I2C_NUM_0` 在那套固件里给了摄像头 SCCB）。本项目原来写的是 `I2C_NUM_0`，
**已改成 `I2C_NUM_1` 对齐**（S3 上两个控制器都能经 GPIO matrix 映射到任意引脚，
机制上说不通 NUM_0 为何会不工作，但三块跑通的板子都写 NUM_1，那就把这个变量消掉）。

### 3.6 GPIO 驱动自检（`CheckI2cPinDrivable`）—— 补上一个被漏掉的检查

`idle-level check` 只证明了**引脚作为输入能读到高**（外部上拉在），
但**证明不了引脚拉得低**。如果 SCL 拉不低，I2C 从根上就发不出 START 条件，
任何从机都不会应答 —— **现象和现在一模一样**。所以补了这个检查：

用**开漏输出**（只拉低、不驱动高，对总线安全）拉低后读回，再释放读回：

```
I Mz95V1Board: GPIO drive check: SCL(GPIO46) pull-low=0 release=1 -> OK      ← 正常
E Mz95V1Board: GPIO drive check: SCL(GPIO46) pull-low=1 release=1 -> ABNORMAL!   ← 拉不低
```

* `pull-low=0 release=1` → ESP32 侧「输入 + 输出 + 上拉」全部正常 → 故障在**上拉节点到芯片之间**
  （没贴片 / 走线断 / 没供电 / CS 被拉低）。软件到此彻底无事可做。
* `pull-low=1` → 引脚被别的电路顶住拉不低（少见，但能解释全部现象）→ 往这个方向查硬件。

### 3.7 换引脚扫描（`CONFIG_GSENSOR_PIN_HUNT`，默认关闭，一次性诊断）

**已执行过一次，结论已拿到**：两轮共 **130 组**引脚组合全部无应答（其中 21 次浮空脚造成的
假 ACK 已被「连续 3 次 ACK + WHO_AM_I」校验排除）；空闲引脚静态电平 **读到高 = 空集**
（10 个空闲脚全部读到低）→ 没有任何空闲脚上挂着 SC7A20 的 SDA/SCL
（芯片内部对 SDA/SCL 有上拉，挂上就会读到高）。
**"接错引脚 / layout 与原理图不一致" 可以彻底排除。**

因为是会打约 130 行日志的一次性工具，现已 `default n`；硬件改动后想复验可以打开。
### 3.8 后续可扩展


`INT1/INT2` 没有接到 ESP32，所以**没有中断**，只能像现在这样轮询。
要做「摇一摇唤醒」「翻转屏幕」，就在同一个 3 秒（或更快）定时器里算门限；
如果以后要低功耗唤醒，需要硬件把 INT 脚引到 ESP32 的 RTC GPIO。

---

## 四、menuconfig 开关一览

| 配置项 | 默认 | 说明 |
|---|---|---|
| `POWER_MANAGEMENT_ENABLE` | y | 电池监控总开关 |
| `POWER_LOG_INTERVAL_SECONDS` | 10 | 电量日志周期 |
| `POWER_DEBUG_DISPLAY` | n | **电量调试显示模式**（临时）：屏幕顶层常驻实时百分比+电池图标，不受聆听/说话/配网影响、拔线也显示；每秒刷新。正式发布保持关闭 |
| `BATTERY_FULL_VOLTAGE` | 4.35V | 满充电压（4.35V / 4.20V），派生 `BATTERY_FULL_MV` |
| `BATTERY_LOW_VOLTAGE_SHUTDOWN` | y | 低压保护开关 |
| `BATTERY_LOW_VOLTAGE_MV` | 3650（mz95 板级） | 低压兜底阈值 mV（mV 范围已放宽到 2800~4000） |
| `BATTERY_LOW_VOLTAGE_SECONDS` | 5（mz95 板级） | 低压持续多少秒才关机 |
| `GSENSOR_ENABLE` | y | 加速度计开关 |
| `GSENSOR_LOG_INTERVAL_SECONDS` | 3 | 加速度日志周期 |
| `AUTO_SHUTDOWN_*` | **当前关闭** | 待机无操作自动关机（原 300 秒，暂时关掉；低电/兜底/长按关机不受影响） |

---

## 五、已知风险 / 注意点

1. **GPIO45/46 是 ESP32-S3 的 strapping 脚**（GPIO45=VDD_SPI 电压选择、GPIO46=启动模式/ROM 打印），
   原理图上这两个脚还有 10K 上拉到 VDD3V3。strapping 只在**复位瞬间**被采样，运行期做 I2C 没问题；
   板子现在能正常启动说明上电时序/efuse 配置是 OK 的。以后如果遇到「上电偶发不启动」，
   可以优先怀疑这两个脚的上电电平。
2. **CHG/DONE 没接到 ESP32**，所以「充电中 vs 已充满」无法区分（见 2.6）。
3. **百分比标定依赖满充电压选择**：如果电芯是 4.2V 而配置选 4.35V，充满时只会显示约 93%。
4. 低压保护采样点在 VCC（负载开关之后），阈值偏保守。
