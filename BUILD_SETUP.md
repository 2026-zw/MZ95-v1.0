# 构建环境配置说明

## 问题描述

项目中存在 `dependencies.lock` 文件包含硬编码的绝对路径问题，导致在不同电脑上无法正常编译。

## 解决方案

### 1. 首次克隆或路径变更时

当你首次克隆仓库或者项目路径发生变化时，需要删除 `dependencies.lock` 文件：

```bash
rm dependencies.lock
```

### 2. 清理构建缓存

```bash
rm -rf build
```

### 3. 重新配置和构建

使用 ESP-IDF 工具链重新配置：

```bash
idf.py menuconfig  # 打开配置菜单
idf.py build       # 构建项目
```

或者在 VSCode 中：
- 按 `Ctrl+Shift+P`
- 选择 `ESP-IDF: SDK Configuration Editor (menuconfig)`

### 4. dependencies.lock 文件

- 该文件已添加到 `.gitignore` 中，不应该提交到仓库
- 每个开发者的本地环境会自动生成适合自己路径的 `dependencies.lock`
- 如果遇到路径相关的错误，删除该文件并重新构建即可

## 本地组件说明

项目的 `components/` 目录下包含以下本地组件（包含特殊修改）：

- `78__esp-ml307` - ML307 4G 模块驱动
- `78__esp-wifi-connect` - WiFi 连接管理
- `78__esp-opus-encoder` - Opus 音频编码器
- `espressif__esp_lvgl_adapter` - LVGL 显示适配器（**IDF 约束已从 `>=5.5` 放宽为 `>=5.4`**，用于在 IDF 5.4.x 上构建）

这些组件已包含在仓库中，**不需要从组件注册中心下载**。

## 网络配置

- 默认网络类型：**WiFi**（热点配网模式）
- 热点名称：`MierxAI-xxxx`
- 可在运行时切换到 4G 网络

## 常见问题

### Q: 版本冲突错误（`no versions of idf match >=5.4.0,<=5.5.x`）？
A: 检查 `components/nertc_sdk/idf_component.yml` 中的 IDF 版本限制是否与你安装的 ESP-IDF 版本匹配。
`espressif/esp_lvgl_adapter` 的官方版本全部要求 IDF `>=5.5`，本仓库已在 `components/espressif__esp_lvgl_adapter/` 内置放宽约束的本地副本，不要删除该目录。

### Q: VS Code 插件里 “设置目标芯片 (Set Target)” 报错？
A: 插件执行 `set-target` 时会**重新生成 `sdkconfig`**，需要带上板级默认值，否则会报
`MZ95 AFE WakeNet requires CONFIG_USE_AUDIO_CODEC_ENCODE_OPUS disabled`。
在 `.vscode/settings.json` 中增加（`.vscode/` 不入库）：

```json
"idf.sdkconfigDefaults": [
  "sdkconfig.defaults",
  "sdkconfig.defaults.esp32s3",
  "firmware/zuowei_v2/mz95-v1.0/sdkconfig.defaults.board"
]
```

配置后重新执行 Set Target 即可。注意 `set-target` 会用默认值覆盖当前 `sdkconfig`，
OTA 地址、表情集等自定义项需在 `menuconfig` 中重新确认。

### Q: 编译时提示找不到组件？
A: 删除 `dependencies.lock` 和 `build/` 目录，重新运行 `idf.py build`

### Q: menuconfig 打开失败？
A: 删除 `build/` 目录，然后重新运行 `idf.py menuconfig`

### Q: 路径错误（类似 `D:\esp32\hangzhou\...`）？
A: 这是旧的绝对路径，删除 `dependencies.lock` 文件即可解决

## 开发环境要求

- **ESP-IDF v5.4.0 ~ v5.5.3**（推荐 v5.5.3）
- CMake 3.16 或更高版本
- Python 3.8 或更高版本

### ESP-IDF 版本说明

项目已配置支持 ESP-IDF v5.5.3。如果你使用不同的 ESP-IDF 版本，可能需要修改以下文件中的版本限制：

- `components/nertc_sdk/idf_component.yml` - 第 6 行的 `version` 字段
