#include "auto_shutdown_timer.h"

#include <esp_log.h>

#define TAG "AutoShutdown"

// 「不能关机」的原因连续存在这么多秒，才算一次真实活动并重新计时。
// 目的是把音频队列、网络状态之类的瞬时抖动（一两秒）滤掉——否则
// 计时会被反复清零，永远攒不够超时时间。
static constexpr int kBlockedResetSeconds = 10;

AutoShutdownTimer::AutoShutdownTimer(int timeout_seconds)
    : timeout_seconds_(timeout_seconds) {
    esp_timer_create_args_t timer_args = {
        .callback = &AutoShutdownTimer::TimerCallback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "auto_shutdown",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &timer_));
}

AutoShutdownTimer::~AutoShutdownTimer() {
    if (timer_ != nullptr) {
        esp_timer_stop(timer_);
        esp_timer_delete(timer_);
        timer_ = nullptr;
    }
}

void AutoShutdownTimer::TimerCallback(void* arg) {
    static_cast<AutoShutdownTimer*>(arg)->Tick();
}

void AutoShutdownTimer::SetEnabled(bool enabled) {
    if (timeout_seconds_ <= 0) {
        if (enabled) {
            ESP_LOGW(TAG, "Not enabled: timeout is %d s", timeout_seconds_);
        }
        return;
    }
    if (enabled == enabled_.load()) {
        return;
    }

    ticks_ = 0;
    blocked_ticks_ = 0;
    shutdown_fired_ = false;
    last_block_reason_.clear();
    enabled_ = enabled;

    if (enabled) {
        ESP_ERROR_CHECK(esp_timer_start_periodic(timer_, 1000 * 1000));
        ESP_LOGI(TAG, "Enabled: shut down after %d s without user activity",
                 timeout_seconds_);
    } else {
        ESP_ERROR_CHECK(esp_timer_stop(timer_));
        ESP_LOGI(TAG, "Disabled");
    }
}

void AutoShutdownTimer::SetBlockReasonProvider(std::function<const char*()> provider) {
    block_reason_ = std::move(provider);
}

void AutoShutdownTimer::OnShutdown(std::function<void()> callback) {
    on_shutdown_ = std::move(callback);
}

void AutoShutdownTimer::NotifyActivity() {
    ticks_ = 0;
    blocked_ticks_ = 0;
    shutdown_fired_ = false;
}

int AutoShutdownTimer::RemainingSeconds() const {
    if (!enabled_ || timeout_seconds_ <= 0) {
        return -1;
    }
    int remaining = timeout_seconds_ - ticks_.load();
    return remaining > 0 ? remaining : 0;
}

void AutoShutdownTimer::Tick() {
    if (!enabled_ || timeout_seconds_ <= 0 || shutdown_fired_) {
        return;
    }

    const char* blocked = block_reason_ ? block_reason_() : nullptr;
    if (blocked != nullptr) {
        int blocked_ticks = ++blocked_ticks_;

        // 抖动保护：不满足条件时不立刻清零（音频队列、网络状态抖一下很常见，
        // 每次都清零的话 5 分钟永远攒不够）。只有连续不满足 kBlockedResetSeconds
        // 秒，才当成一次真实活动（听歌、对话…）重新开始计时。
        if (blocked_ticks >= kBlockedResetSeconds && ticks_.load() != 0) {
            ESP_LOGI(TAG, "Countdown reset: %s", blocked);
            ticks_ = 0;
        }

        // 日志只在「原因变化」或每 60 秒时打一条，方便现场定位为什么不关机
        if (last_block_reason_ != blocked || blocked_ticks % 60 == 0) {
            last_block_reason_ = blocked;
            ESP_LOGI(TAG, "Hold: %s (held %d s, countdown %d/%d s)", blocked,
                     blocked_ticks, ticks_.load(), timeout_seconds_);
        }
        return;
    }

    if (!last_block_reason_.empty()) {
        ESP_LOGI(TAG, "Standby: counting down %d s without user activity",
                 timeout_seconds_);
        last_block_reason_.clear();
    }
    blocked_ticks_ = 0;

    int ticks = ++ticks_;
    if (ticks < timeout_seconds_) {
        // 平时保持安静，只在快到头时提示一次
        if (timeout_seconds_ > 60 && ticks == timeout_seconds_ - 30) {
            ESP_LOGW(TAG, "No user activity for %d s, shutting down in %d s",
                     ticks, timeout_seconds_ - ticks);
        }
        return;
    }

    ESP_LOGW(TAG, "No user activity for %d s, request shutdown", ticks);
    ticks_ = 0;
    shutdown_fired_ = true;
    if (on_shutdown_) {
        on_shutdown_();
    }
}
