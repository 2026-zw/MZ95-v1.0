#pragma once

#include <atomic>
#include <functional>
#include <string>

#include <esp_timer.h>

// 无操作自动关机计时器。
//
// 只在一部分「待机」状态下才计时，具体是哪些状态由板级通过
// SetBlockReasonProvider() 决定（mz95-v1.0 用的是 idle / AP 配网 / 待激活）。
// 别的状态（聆听、说话、升级…）一律不计时。
//
// 计时期间任何一次用户操作都要调用 NotifyActivity() 把计时清零，
// 例如按键、触摸、唤醒词。另外，只要「不能关机」的原因连续存在超过
// kBlockedResetSeconds 秒（见 .cc），也会当成一次真实活动重新计时；
// 只短暂不满足（音频队列抖动之类）则只暂停计时、不清零。
//
// 「怎么关机」由板级通过 OnShutdown() 给出（例如拉低电源保持引脚断电），
// 本类只负责计时，不碰任何硬件。
//
// 线程安全：Tick() 跑在 esp_timer 任务，NotifyActivity() 可能从按键任务、
// 触摸任务或 HTTP 任务调用，因此内部状态用 atomic 保护。
class AutoShutdownTimer {
public:
    // timeout_seconds <= 0 表示不启用
    explicit AutoShutdownTimer(int timeout_seconds);
    ~AutoShutdownTimer();

    AutoShutdownTimer(const AutoShutdownTimer&) = delete;
    AutoShutdownTimer& operator=(const AutoShutdownTimer&) = delete;

    void SetEnabled(bool enabled);

    // 板级给出：返回 nullptr 表示「现在可以自动关机」；否则返回不能关机的原因。
    // 原因必须是静态字符串（例如 "DC/USB powered (battery only)"），
    // 只会被用来打日志，方便现场定位「为什么不关机」。
    void SetBlockReasonProvider(std::function<const char*()> provider);

    // 板级给出：真正做到关机的动作，只在超时那一刻调用一次
    void OnShutdown(std::function<void()> callback);

    // 用户有操作：重新计时
    void NotifyActivity();

    // 距离关机还剩多少秒；-1 表示当前没在计时（调试/界面用）
    int RemainingSeconds() const;

private:
    static void TimerCallback(void* arg);
    void Tick();

    esp_timer_handle_t timer_ = nullptr;
    int timeout_seconds_ = 0;
    std::atomic<int> ticks_{0};
    std::atomic<int> blocked_ticks_{0};
    std::atomic<bool> enabled_{false};
    std::atomic<bool> shutdown_fired_{false};
    std::function<const char*()> block_reason_;
    std::function<void()> on_shutdown_;

    // 只被 Tick()（esp_timer 任务）访问，用来把日志压到「原因变化时 + 每分钟一次」
    std::string last_block_reason_;
};
