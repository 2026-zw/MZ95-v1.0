# Page Manager

一个面向嵌入式 LVGL 的轻量级页面栈管理器，同时兼容 **ESP-IDF** 和 **标准 CMake**（PC 模拟器）。

## 特性

- 页面栈导航（push / pop / replace）
- 页面生命周期回调（create / show / hide / destroy / event）
- 线程安全的事件投递（lock-free MPSC 队列）
- 导航数据传递（push 时携带数据，页面内读取）
- 页面结果回传（页面向外发送数据）
- keep_alive 模式（页面在后台保持存活）
- 平台抽象（ESP-IDF 使用 PSRAM 优先分配 + esp_log，PC 使用 malloc + printf）

## 集成方式

### ESP-IDF

将本目录放入 `components/` 下，CMakeLists.txt 自动走 `idf_component_register` 路径：

```
project/
├── components/
│   └── page_manager/      ← 放这里
│       ├── CMakeLists.txt
│       ├── include/
│       │   └── page_manager.h
│       └── src/
│           └── page_manager.c
├── main/
└── CMakeLists.txt
```

无需额外配置，ESP-IDF 构建系统自动发现组件。

### 标准 CMake

通过 `add_subdirectory` 引入，生成 `page_manager` 静态库目标：

```cmake
# 你的 CMakeLists.txt
add_subdirectory(path/to/page_manager page_manager)

add_executable(my_app main.c)
target_link_libraries(my_app page_manager lvgl)
```

前提：消费者必须提供名为 `lvgl` 的 CMake 目标（可以是 `add_library` 或 `find_package` 产生的）。

## API 参考

### 管理器生命周期

| API | 说明 |
|---|---|
| `pm_create(disp)` | 创建页面管理器，绑定到指定显示（NULL 用默认显示） |
| `pm_destroy(pm)` | 销毁管理器，释放所有资源 |

### 页面注册与导航

| API | 说明 |
|---|---|
| `pm_register_page(pm, name, callbacks, user_data)` | 注册页面类型（不会压栈） |
| `pm_push(pm, page)` | 压入页面 |
| `pm_push_with_data(pm, page, data, len)` | 压入页面并携带导航数据 |
| `pm_pop(pm)` | 弹出栈顶页面（不能弹出最后一个） |
| `pm_pop_to(pm, page)` | 弹出到指定页面 |
| `pm_replace_top(pm, page)` | 替换栈顶页面 |
| `pm_replace_top_with_data(pm, page, data, len)` | 替换栈顶并携带导航数据 |

### 页面查询

| API | 说明 |
|---|---|
| `pm_get_top_page(pm)` | 获取栈顶页面 |
| `pm_get_page_at(pm, index)` | 按索引获取页面（0 = 栈底） |
| `pm_get_stack_depth(pm)` | 获取栈深度 |
| `pm_get_page_root(page)` | 获取页面的 LVGL 根对象 |
| `pm_get_page_name(page)` | 获取页面名称 |
| `pm_get_page_user_data(page)` | 获取注册时的 user_data |
| `pm_has_page(pm, page)` | 页面是否在栈中 |
| `pm_is_top(pm, page)` | 页面是否是栈顶 |
| `pm_get_nav_data(page, &out_len)` | 获取页面的导航数据 |

### 页面配置

| API | 说明 |
|---|---|
| `pm_page_set_keep_alive(page, enable)` | 设置 keep_alive（被覆盖时保留而不销毁） |
| `pm_page_get_keep_alive(page)` | 查询 keep_alive 状态 |

### 事件系统（外部 → 页面）

| API | 说明 |
|---|---|
| `pm_send_event(pm, event_id, data, len)` | 线程安全投递事件到栈顶页面 |
| `pm_send_event_broadcast(pm, event_id, data, len)` | 广播事件到栈内所有页面 |

### 结果回传（页面 → 外部）

| API | 说明 |
|---|---|
| `pm_on_action(pm, handler, user_data)` | 注册全局结果回调 |
| `pm_send_action(pm, result_id, data, len)` | 页面向外发送结果数据 |

## 页面生命周期回调

```c
typedef struct {
    void (*on_create)(lv_obj_t *root, void *user_data);
    void (*on_show)(lv_obj_t *root, void *user_data);
    void (*on_hide)(lv_obj_t *root, void *user_data);
    void (*on_destroy)(lv_obj_t *root, void *user_data);
    void (*on_event)(lv_obj_t *root, int event_id,
                     const void *data, size_t data_len, void *user_data);
} pm_page_cbs_t;
```

| 回调 | 触发时机 | 典型用途 |
|---|---|---|
| `on_create` | 页面首次进入栈 | 创建 UI 控件、绑定事件 |
| `on_show` | 页面变为可见 | 刷新数据、启动动画 |
| `on_hide` | 页面被新页面覆盖（keep_alive 时） | 暂停动画 |
| `on_destroy` | 页面从栈中移除 | 释放资源 |
| `on_event` | 收到外部事件 | 更新 UI 数据 |

所有回调在 LVGL 线程执行，持有 LVGL 锁。

## 数据流

```
         pm_send_event()              on_event 回调
外部 ───────────────────→ 页面管理器 ──────────────→ 页面

         pm_push_with_data()          pm_get_nav_data()
外部 ───────────────────→ 导航数据 ──────────────→ 页面

         pm_send_action()             action_handler 回调
页面 ───────────────────→ 页面管理器 ──────────────→ 外部
```

## 使用示例

### 注册页面并导航

```c
// 定义页面回调
static void my_page_on_create(lv_obj_t *root, void *user_data) {
    lv_obj_t *label = lv_label_create(root);
    lv_label_set_text(label, "Hello");
}

static void my_page_on_event(lv_obj_t *root, int event_id,
                              const void *data, size_t len, void *user_data) {
    if (event_id == EVT_UPDATE_TEXT) {
        // 处理事件
    }
}

// 注册并使用
pm_page_cbs_t cbs = {
    .on_create = my_page_on_create,
    .on_event  = my_page_on_event,
};
pm_page_t *page = pm_register_page(pm, "MyPage", &cbs, NULL);
pm_push(pm, page);
```

### 线程安全地发送事件

```c
// 从任意线程调用（FreeRTOS 任务、定时器回调等）
// 不需要持有 LVGL 锁
void timer_callback(void) {
    app_time_event_t evt = {.time = "12:00"};
    pm_send_event(g_pm, EVT_TIME_UPDATE, &evt, sizeof(evt));
}
```

### 页面携带导航数据

```c
// 压入时携带数据
wifi_info_t info = {.ssid = "MyWiFi"};
pm_push_with_data(pm, wifi_page, &info, sizeof(info));

// 页面内读取
static void wifi_on_create(lv_obj_t *root, void *user_data) {
    size_t len;
    const wifi_info_t *info = pm_get_nav_data(
        /* 需要 page handle，通常通过 user_data 传入 */, &len);
}
```

### 页面回传结果

```c
// 外部注册结果处理器
static void on_page_result(pm_page_t *page, int result_id,
                            const void *data, size_t len, void *user_data) {
    if (result_id == RESULT_WIFI_SELECTED) {
        const char *ssid = (const char *)data;
        printf("用户选择了 WiFi: %s\n", ssid);
    }
}
pm_on_action(pm, on_page_result, NULL);

// 页面内部（比如按钮点击回调中）发出结果
// pm 句柄通过 user_data 或全局变量获得
static void on_btn_click(lv_event_t *e) {
    pm_t *pm = /* ... */;
    pm_send_action(pm, RESULT_WIFI_SELECTED, "MyWiFi", strlen("MyWiFi") + 1);
}
```

### keep_alive 页面

```c
// 注册后设置，页面被覆盖时不会销毁，回来时不会重新创建
pm_page_t *chat = pm_register_page(pm, "Chat", &chat_cbs, NULL);
pm_page_set_keep_alive(chat, true);
```

## 编译配置

通过编译宏可调整行为（在 CMake 中通过 `target_compile_definitions` 或 ESP-IDF 的 `menuconfig` 设置）：

| 宏 | 默认值 | 说明 |
|---|---|---|
| `PM_MAX_STACK_DEPTH` | 16 | 最大页面栈深度 |
| `PM_ANIM_DURATION_MS` | 0 | 页面切换动画时长（0 = 无动画） |

## 目录结构

```
page_manager/
├── CMakeLists.txt        # 双模式构建（ESP-IDF / 标准 CMake）
├── README.md
├── include/
│   └── page_manager.h    # 公共 API 头文件
└── src/
    └── page_manager.c    # 实现（含平台抽象层）
```
