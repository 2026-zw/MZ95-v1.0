# ML307 4G 模组稳定性修复指南

> 适用项目：xiaozhi-esp32 (ZwMz01C3Lcd / Mz73S3Sm board)
> ML307 组件版本：v3.2.8 (78/esp-ml307)

## 问题现象

### 长 TTS 播放时 TCP 周期性断连（每 ~35 秒）

```
TTS 播放开始 → ~22s → Send data chunk timeout (retry 1/3) 
→ ~28s → retry 2/3 → ~34s → retry 3/3 → WebSocket 断连
→ Audio send queue full 风暴 → 重连 → 循环重复
```

**日志示例：**
```
I (22419) STATE: speaking
W (52029) Ml307Tcp: Send data chunk timeout, retry 1/3
W (52629) Ml307Tcp: Send data chunk timeout, retry 2/3
E (53229) Ml307Tcp: Failed to send data chunk after 3 retries
I (54229) WS: Websocket disconnected
```

## 根因分析

### 问题 1：WebSocket Ping/Pong 死锁（最严重，必修复）

**触发流程：**
```
服务器 → WebSocket Ping(0x9) → ML307 UART → ReceiveTask 解析
→ web_socket.cc HandleFrame: case 0x9
→ SendControlFrame(0xA) [同步调用！]
→ tcp_->Send() → SendCommand("AT+MIPSEND=...")
→ 等待 AT_EVENT_COMMAND_DONE ──┐
                                │
ReceiveTask 被自己阻塞 ←────────┘ (无法处理 AT 响应 OK)
→ SendCommand 超时 → TCP 断连 → WebSocket 断开
```

**定位代码：** `components/78__esp-ml307/src/web_socket.cc` 约 383 行
```cpp
case 0x9: // Ping
    // ❌ 错误：在 ReceiveTask 回调栈中同步发送！
    SendControlFrame(0xA, payload.data(), payload_length);
    break;
```

**修复：** 将 Pong 发送投递到独立线程
```cpp
case 0x9: // Ping
    // ✅ 异步发送 Pong，不阻塞 ReceiveTask
    std::thread([this, payload, payload_length]() {
        SendControlFrame(0xA, payload.data(), payload_length);
    }).detach();
    break;
```

### 问题 2：GatewayProtocol 回调中同步 SendText（同样死锁）

**触发流程：**
```
WebSocket 收到 asr_stop / asr_done → HandleJsonMessage → HandleAsrDone
→ SendChatStart() → SendText() → websocket_->Send() → tcp_->Send()
→ SendCommand("AT+MIPSEND=...") → 等待响应
→ ReceiveTask 被阻塞 → 无法解析 AT 响应 → 超时
```

**定位代码：** `main/protocols/gateway_protocol.cc`

`HandleAsrResult` 约 1067 行：
```cpp
// ❌ 在 ReceiveTask 回调中直接 SendText
SendText(BuildMessage(next_seq_++, "asr_stop", nullptr));
```

`HandleAsrDone` 约 1215 行：
```cpp
// ❌ 在 ReceiveTask 回调中直接 SendChatStart
SendChatStart(asr_final_text_);
```

**修复：** 通过 `Application::Schedule()` 投递到主任务发送
```cpp
// ✅ 异步投递
Application::GetInstance().Schedule([this, text = asr_final_text_]() {
    SendChatStart(text);
});
```

### 问题 3：TTS 期间心跳抢 UART

30 秒心跳定时器在 TTS 播放期间仍尝试通过 TCP 发送 JSON 消息，与 TTS 二进制音频数据竞争 UART。

**修复：** 心跳发送前检查状态
```cpp
void GatewayProtocol::HeartbeatTimerCallback(TimerHandle_t xTimer) {
    // ✅ TTS 播放期间跳过心跳
    if (proto->session_state_ == GATEWAY_SESSION_PLAYING) return;
    // ... 发送心跳
}
```

### 问题 4：CSQ/CEREG 实时查询阻塞

`GetCsq()` 和 `GetRegistrationState()` 每次调用都发送 AT 指令，TTS 期间 UART 繁忙时超时。

**定位代码：** `components/78__esp-ml307/src/at_modem.cc`
```cpp
int AtModem::GetCsq() {
    if (!at_uart_->SendCommand("AT+CSQ", 100)) {  // ❌ 每次都查询
        ESP_LOGE(TAG, "Failed to send AT+CSQ command");
    }
    return csq_;
}
```

**修复：** 直接返回 URC 缓存的 `csq_` 值
```cpp
int AtModem::GetCsq() {
    return csq_;  // ✅ csq_ 由 +CSQ URC 自动更新
}
```
并在 `StartNetwork()` 中做一次初始查询即可。

### 问题 5：UART 缓冲区不足

默认 RX 缓冲区 4KB，460800bps 下 TTS 二进制数据约 46KB/s，约 0.1 秒填满。

**修复：** `components/78__esp-ml307/src/at_uart.cc`
```cpp
// ❌ 原值
ESP_ERROR_CHECK(uart_driver_install(uart_num_, 1024 * 4, 0, 15, &event_queue_handle_, 0));

// ✅ 修复
ESP_ERROR_CHECK(uart_driver_install(uart_num_, 1024 * 32, 1024 * 2, 15, &event_queue_handle_, 0));
```

### 问题 6：Opus 解码阻塞 ReceiveTask（仅 Unisoc 网关方案）

如果使用 Gateway 协议的 `OnIncomingOpusAudio` 回调，应用层可能在 ReceiveTask 上同步解码 Opus。

**修复：** 拷贝数据后异步投递
```cpp
gateway_protocol->OnIncomingOpusAudio([this](const uint8_t* data, size_t len, int sr) {
    if (device_state_ == kDeviceStateSpeaking) {
        std::vector<uint8_t> opus_copy(data, data + len);
        Schedule([this, d = std::move(opus_copy), sr]() {
            audio_service_.PushOpusToPlaybackQueue(d.data(), d.size(), sr);
        });
    }
});
```

## 修复清单

| 优先级 | 文件 | 问题 | 修复方式 |
|--------|------|------|----------|
| **P0** | `78__esp-ml307/src/web_socket.cc` | Ping/Pong 死锁 → 35s 断连 | `std::thread` 异步 Pong |
| **P0** | `gateway_protocol.cc` | 回调中 SendText 死锁 | `Schedule()` 异步 |
| **P1** | `gateway_protocol.cc` | TTS 期间心跳 | 跳过 PLAYING 状态 |
| **P1** | `78__esp-ml307/src/at_modem.cc` | CSQ/CEREG 实时查询 | 用缓存值 |
| **P2** | `78__esp-ml307/src/at_uart.cc` | UART 缓冲不足 | 4KB→32KB, 加 TX 2KB |
| **P3** | `application.cc` | Opus 解码阻塞 | Schedule 异步 |

## 验证方式

1. 切换到 4G 模式
2. 说一个长故事请求（如"讲一个超级长的故事"）
3. 观察日志不再出现 `Send data chunk timeout` 和 `Websocket disconnected`
4. TTS 播完后自动回到 listening 状态，无需手动按键恢复
