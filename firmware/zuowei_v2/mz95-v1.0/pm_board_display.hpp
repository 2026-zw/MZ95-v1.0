#pragma once

#include "display/lcd_display.h"
#include "chat_session/chat_session_manager.h"
#include "esp_lv_adapter.h"
#include "esp_lcd_panel_ops.h"
#include "lvgl_theme.h"
#include "page_manager.h"
#include "app_pages.h"
#include "app_fonts.h"
#include "page_chat_gif.h"
#include "app_toast.h"
#include "lv_vpg.h"
#include "libs/qrcode/lv_qrcode.h"
#include "application.h"
#include "settings.h"
#include "esp_timer.h"
#include "esp_lv_decoder.h"
#include "esp_littlefs.h"
#include "ble_vpg_receiver.h"
#include "vpg_http_download.h"
#include <cstring>
#include <cstring>
#include <ctime>

#define TAG "PmDisplay"

// 开机动画：boot.vpg（由 boot.vpg 经 gif_to_vpg.py 的 vpg_to_c_array 转成
// firmware/zuowei_v2/mz95-v1.0/boot_vpg.c，编进 main 组件，只对本板生效）。
extern "C" {
extern const lv_image_dsc_t boot_vpg;
}

/* 头部舵机命令发送函数（实现在 mz73-s3-sm.cc；MZ95 无头部舵机，故不编译该钩子）*/
#ifdef HEAD_SERVO_GPIO
extern void send_head_servo_emotion(const char* emotion);
#endif

struct AngleMap {
    int a_0;
    int a_90;
    int a_180;
    int a_270;
};

class PmBoardDisplay : public LcdDisplay {
    ChatSessionManager* chat_session_manager_ = nullptr;
public:
    void SetChatSessionManager(ChatSessionManager* manager) {
        chat_session_manager_ = manager;
    }
    PmBoardDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                   int width, int height, int offset_x, int offset_y,
                   bool mirror_x, bool mirror_y, bool swap_xy, AngleMap angle_map
#ifdef CONFIG_MZ73_DUAL_LCD
                   , esp_lcd_panel_io_handle_t panel_io_2 = nullptr, esp_lcd_panel_handle_t panel_2 = nullptr
#endif
                   )
        : LcdDisplay(panel_io, panel, width, height)
#ifdef CONFIG_MZ73_DUAL_LCD
        , panel_io_2_(panel_io_2), panel_2_(panel_2)
#endif
    {

        // Turn panel on
        ESP_LOGI(TAG, "Turning display on");
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_, true));

        // Initialize LVGL adapter
        ESP_LOGI(TAG, "Initialize LVGL adapter");
        esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
        adapter_cfg.task_core_id = -1;
        adapter_cfg.task_priority = 6;
        adapter_cfg.task_stack_size = 12240;
        adapter_cfg.tick_period_ms = 16;
        adapter_cfg.task_max_delay_ms = 1000;
        ESP_ERROR_CHECK(esp_lv_adapter_init(&adapter_cfg));

        {
            esp_vfs_littlefs_conf_t conf = {
                .base_path = "/assets1",
                .partition_label = "assets1",
                .format_if_mount_failed = true,
            };
            esp_err_t err = esp_vfs_littlefs_register(&conf);
            if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
                ESP_LOGW(TAG, "Failed to mount assets1: %s", esp_err_to_name(err));
            } else {
                ESP_LOGI(TAG, "assets1 littlefs mounted");
            }
        }

        // Register primary display
        ESP_LOGI(TAG, "Registering LCD display");
        esp_lv_adapter_display_config_t disp_cfg =
            ESP_LV_ADAPTER_DISPLAY_SPI_WITH_PSRAM_DEFAULT_CONFIG(
                panel_,    // LCD 面板句柄
                panel_io_, // LCD 面板 IO 句柄（某些接口可为 NULL）
                (uint16_t)width_,       // 水平分辨率
                (uint16_t)height_,      // 垂直分辨率
                ESP_LV_ADAPTER_ROTATE_0 // 旋转角度
            );
        display_ = esp_lv_adapter_register_display(&disp_cfg);

        if (mirror_x || mirror_y || swap_xy) {
            esp_lcd_panel_mirror(panel_, mirror_x, mirror_y);
            if (swap_xy) esp_lcd_panel_swap_xy(panel_, true);
        }

#ifdef CONFIG_MZ73_DUAL_LCD
        // Register secondary display
        if (panel_io_2_ != nullptr && panel_2_ != nullptr) {
            ESP_LOGI(TAG, "Registering secondary LCD display");
            ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_2_, true));

            esp_lv_adapter_display_config_t disp_cfg2 =
                ESP_LV_ADAPTER_DISPLAY_SPI_WITH_PSRAM_DEFAULT_CONFIG(
                    panel_2_,
                    panel_io_2_,
                    (uint16_t)width_,
                    (uint16_t)height_,
                    ESP_LV_ADAPTER_ROTATE_0
                );
            display_2_ = esp_lv_adapter_register_display(&disp_cfg2);

            if (mirror_x || mirror_y || swap_xy) {
                esp_lcd_panel_mirror(panel_2_, mirror_x, mirror_y);
                if (swap_xy) esp_lcd_panel_swap_xy(panel_2_, true);
            }
            ESP_LOGI(TAG, "Secondary display registered: %p", display_2_);
        }
#endif

        if (offset_x != 0 || offset_y != 0) {
            lv_display_set_offset(display_, offset_x, offset_y);
        }

        esp_lv_decoder_handle_t decoder_handle = NULL;
        esp_lv_decoder_init(&decoder_handle);

        ESP_ERROR_CHECK(esp_lv_adapter_start());

        {
          DisplayLockGuard lock(this);
          if (pm_)
            return;

          pm_ = pm_create(lv_display_get_default());
          if (!pm_)
            return;

          app_pages_register_all(pm_);
          app_toast_init();
          pm_on_action(pm_, &PmBoardDisplay::OnPageResult, this);
          pm_push(pm_, app_page(APP_PAGE_CHAT_GIF));
          StartBootAnimation();  // 开机动画：播完自动收掉，露出下面的表情页

        }

#ifdef CONFIG_MZ73_DUAL_LCD
        // 初始化第二块屏的 page manager（显示 VPG 表情动画）
        if (display_2_ != nullptr) {
            DisplayLockGuard lock(this);
            // 切换默认 display，让 pm_create 和 page UI 创建到第二块屏上
            lv_display_t *orig_default = lv_display_get_default();
            lv_display_set_default(display_2_);
            pm_2_ = pm_create(display_2_);
            if (pm_2_) {
                app_pages_register_all(pm_2_);
#if defined(CONFIG_MZ73_DUAL_LCD_DIFF_EMOJI)
                pm_push(pm_2_, app_page(APP_PAGE_CHAT_GIF_SEC));
                ESP_LOGI(TAG, "Secondary page manager with DIFFERENT emoji set (LXH)");
#elif defined(CONFIG_MZ73_DUAL_LCD_LR_EMOJI)
                pm_push(pm_2_, app_page(APP_PAGE_CHAT_GIF_SEC));
                ESP_LOGI(TAG, "Secondary page manager with LR emoji set (Right)");
#else
                pm_push(pm_2_, app_page(APP_PAGE_CHAT_GIF));
                ESP_LOGI(TAG, "Secondary page manager with SAME emoji set");
#endif
            }
            // 恢复默认 display 为主屏
            lv_display_set_default(orig_default);
        }
#endif

        esp_timer_create_args_t idle_args = {
            .callback = &PmBoardDisplay::IdleTimerCallback,
            .arg = this,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "pm_idle_timer",
            .skip_unhandled_events = true,
        };
        esp_timer_create(&idle_args, &idle_timer_);
    }

    ~PmBoardDisplay() {
        if (uuid_timer_) { esp_timer_stop(uuid_timer_); esp_timer_delete(uuid_timer_); }
        if (warning_timer_) { esp_timer_stop(warning_timer_); esp_timer_delete(warning_timer_); }
        {
            DisplayLockGuard lock(this);
            if (uuid_overlay_) lv_obj_delete(uuid_overlay_);
            if (wifi_config_uuid_overlay_) lv_obj_delete(wifi_config_uuid_overlay_);
            if (charging_timer_) lv_timer_delete(charging_timer_);
            if (charging_overlay_) lv_obj_delete(charging_overlay_);
            if (warning_banner_) lv_obj_delete(warning_banner_);
        }
#ifdef CONFIG_MZ73_DUAL_LCD
        if (pm_2_) { pm_destroy(pm_2_); pm_2_ = nullptr; }
#endif
        if (idle_timer_) { esp_timer_stop(idle_timer_); esp_timer_delete(idle_timer_); }
        if (boot_overlay_timer_) { esp_timer_stop(boot_overlay_timer_); esp_timer_delete(boot_overlay_timer_); }
        if (pm_) pm_destroy(pm_);
    }

    pm_t* GetPageManager() { return pm_; }

    bool PagesReady() const { return pm_ != nullptr; }

    void RequestStartupUuidQr(const std::string& uuid) {
        DisplayLockGuard lock(this);
        if (uuid_shown_ || uuid.empty()) return;
        startup_uuid_ = uuid;
        TryShowStartupUuidQr();
    }

    void ShowWifiConfigUuidQr(const std::string& uuid) {
        DisplayLockGuard lock(this);
        if (wifi_config_uuid_overlay_) return;
        wifi_config_uuid_overlay_ = CreateUuidQrOverlay(uuid);
        if (boot_overlay_) lv_obj_move_foreground(boot_overlay_);
    }

    void HideWifiConfigUuidQr() {
        DisplayLockGuard lock(this);
        if (wifi_config_uuid_overlay_) {
            lv_obj_delete(wifi_config_uuid_overlay_);
            wifi_config_uuid_overlay_ = nullptr;
        }
    }

    void StartIdleTimer() {
        if (idle_timer_) {
            esp_timer_stop(idle_timer_);
            esp_timer_start_once(idle_timer_, 20 * 1000 * 1000ULL);
        }
    }

    void StopIdleTimer() {
        if (idle_timer_) {
            esp_timer_stop(idle_timer_);
        }
    }

    void PostMusicProgress(int current, int total) {
        if (!pm_) return;
        app_music_progress_t evt = { .current = current, .total = total };
        pm_send_event(pm_, APP_EVT_MUSIC_PROGRESS, &evt, sizeof(evt));
    }

    void PostMusicTitle(const char *title) {
        if (!pm_) return;
        pm_send_event(pm_, APP_EVT_MUSIC_TITLE, title, strlen(title) + 1);
    }

    void PostMusicLyric(const char *lyric) {
        if (!pm_) return;
        pm_send_event(pm_, APP_EVT_MUSIC_LYRIC, lyric, strlen(lyric) + 1);
    }

    void PostMusicState(bool playing) {
        if (!pm_) return;
        app_music_state_t evt = { .playing = playing };
        pm_send_event(pm_, APP_EVT_MUSIC_PLAY_STATE, &evt, sizeof(evt));
    }

    void HideMusicProgress() {
        if (!pm_) return;
        pm_send_event(pm_, APP_EVT_MUSIC_HIDE, NULL, 0);
    }

    void PostDeviceState(int state) {
        if (!pm_) return;
        app_state_event_t evt = { .state = state };
        pm_send_event(pm_, APP_EVT_DEVICE_STATE, &evt, sizeof(evt));
    }

    // 4 格从低到高对应 25/50/75/100：
    //   <=25% -> 1 格   26~50% -> 2 格
    //   51~75% -> 3 格  76~100% -> 4 格
    // 只有 0/无效读数才全空（0 格）。
    static int PercentToBarLevel(int percent) {
        if (percent <= 0) {
            return 0;
        }
        if (percent > 100) {
            percent = 100;
        }
        if (percent <= 25) {
            return 1;
        }
        if (percent <= 50) {
            return 2;
        }
        if (percent <= 75) {
            return 3;
        }
        return 4;
    }

    // 开机动画期间延后充电提示，避免顶层遮挡动画。
    // force=true：低电量关机前强制借用这个电池动画，即使开机动画还在播放。
    // 非 force 的充电显示会常驻，直到拔线或被 SetBatteryOverlaySuppressed 让出屏幕。
    void PostBatteryStatus(int percent, bool charging, bool force = false) {
        DisplayLockGuard lock(this);
        last_battery_percent_ = percent;
        last_battery_charging_ = charging;
#ifndef CONFIG_POWER_DEBUG_DISPLAY
        if (!charging) {
            // 低电量关机时强制显示的是“电池动画”，不要被紧随其后的
            // 真实充电状态（charging=false）立刻隐藏。
            if (battery_animation_forced_) {
                return;
            }
            pending_charging_percent_ = -1;
            HideBatteryOverlayLocked();
            return;
        }
        if (battery_overlay_suppressed_ && !force) {
            // 聆听/说话/配网时让位给表情或二维码；数值已记录，解除后恢复。
            HideBatteryOverlayLocked();
            return;
        }
#else
        // 电量调试显示模式：拔线、聆听、说话、配网时都不隐藏，常驻显示。
#endif
        if (boot_overlay_ && !force) {
            pending_charging_percent_ = percent;
            return;
        }
        if (force) {
            battery_animation_forced_ = true;
        }
        if (!charging_overlay_) {
            charging_overlay_ = lv_obj_create(lv_layer_top());
            lv_obj_set_size(charging_overlay_, LV_HOR_RES, LV_VER_RES);
            lv_obj_center(charging_overlay_);
            lv_obj_set_style_bg_color(charging_overlay_, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(charging_overlay_, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(charging_overlay_, 0, 0);
            lv_obj_set_style_radius(charging_overlay_, 0, 0);
            lv_obj_remove_flag(charging_overlay_, LV_OBJ_FLAG_SCROLLABLE);

            // 用 LVGL 基础图元直接画一个电池：空心圆角矩形当电池身、小方块当正极，
            // 电量格填在电池身内部（1~4 格），不再额外摆一排独立方块。
            // 全部是矢量图元，不需要图片素材，尺寸只改下面的 kBat* 常量。
            charging_battery_ = lv_obj_create(charging_overlay_);
            lv_obj_set_size(charging_battery_, kBatBodyW + kBatTipW, kBatBodyH);
            lv_obj_align(charging_battery_, LV_ALIGN_CENTER, 0, 0);
            lv_obj_set_style_bg_opa(charging_battery_, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(charging_battery_, 0, 0);
            lv_obj_set_style_pad_all(charging_battery_, 0, 0);
            lv_obj_remove_flag(charging_battery_, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(charging_battery_, LV_OBJ_FLAG_CLICKABLE);

            // 电池身：只有描边，内部透明，用来当“格子”的容器。
            charging_body_ = lv_obj_create(charging_battery_);
            lv_obj_set_size(charging_body_, kBatBodyW, kBatBodyH);
            lv_obj_set_pos(charging_body_, 0, 0);
            lv_obj_set_style_radius(charging_body_, 10, 0);
            lv_obj_set_style_bg_opa(charging_body_, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(charging_body_, kBatBorder, 0);
            lv_obj_set_style_pad_all(charging_body_, 0, 0);
            lv_obj_remove_flag(charging_body_, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(charging_body_, LV_OBJ_FLAG_CLICKABLE);

            // 正极凸头，贴在电池身右侧中部。
            charging_tip_ = lv_obj_create(charging_battery_);
            lv_obj_set_size(charging_tip_, kBatTipW, kBatTipH);
            lv_obj_set_pos(charging_tip_, kBatBodyW, (kBatBodyH - kBatTipH) / 2);
            lv_obj_set_style_radius(charging_tip_, 3, 0);
            lv_obj_set_style_border_width(charging_tip_, 0, 0);
            lv_obj_set_style_pad_all(charging_tip_, 0, 0);
            lv_obj_remove_flag(charging_tip_, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(charging_tip_, LV_OBJ_FLAG_CLICKABLE);

            // 内部 4 格：亮几格就是 25/50/75/100，未点亮的格子用浅灰占位。
            for (int i = 0; i < 4; i++) {
                lv_obj_t* seg = lv_obj_create(charging_body_);
                lv_obj_set_size(seg, kBatSegW, kBatSegH);
                lv_obj_set_pos(seg, kBatSegX0 + i * (kBatSegW + kBatSegGap), kBatSegY0);
                lv_obj_set_style_radius(seg, 2, 0);
                lv_obj_set_style_border_width(seg, 0, 0);
                lv_obj_set_style_pad_all(seg, 0, 0);
                lv_obj_remove_flag(seg, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_remove_flag(seg, LV_OBJ_FLAG_CLICKABLE);
                charging_bars_[i] = seg;
            }

#ifdef CONFIG_POWER_DEBUG_DISPLAY
            // 电量调试显示模式：电池图标下方显示实时百分比。
            battery_percent_label_ = lv_label_create(charging_overlay_);
            lv_obj_set_style_text_font(battery_percent_label_, APP_FONT_PUHUI_20, 0);
            lv_obj_set_style_text_color(battery_percent_label_, lv_color_black(), 0);
            lv_obj_align(battery_percent_label_, LV_ALIGN_CENTER, 0, kBatBodyH / 2 + 20);
            lv_label_set_text(battery_percent_label_, "--");
#endif

            charging_timer_ = lv_timer_create([](lv_timer_t* timer) {
                auto* self = static_cast<PmBoardDisplay*>(lv_timer_get_user_data(timer));
                self->battery_animation_forced_ = false;
#ifdef CONFIG_POWER_DEBUG_DISPLAY
                // 调试模式常驻，不自动收起。
                lv_timer_pause(timer);
#else
                // 充电时常驻：只有强制动画（低电量关机）才在 2 秒后收起。
                if (self->last_battery_charging_ && !self->battery_overlay_suppressed_) {
                    lv_timer_pause(timer);
                    return;
                }
                lv_anim_delete(self->charging_battery_, nullptr);
                lv_obj_add_flag(self->charging_overlay_, LV_OBJ_FLAG_HIDDEN);
                lv_timer_pause(timer);
#endif
            }, 2000, this);
        }

        // 外壳用强调色（充电=琥珀，满格=绿）；格数填在电池身内部。
        const int bar_level = PercentToBarLevel(percent);
        const bool full = bar_level >= 4;
        const lv_color_t on_color = lv_color_hex(full ? 0x18834C : 0xA66B00);
        const lv_color_t off_color = lv_color_hex(0xE6E6E6);

        lv_obj_set_style_border_color(charging_body_, on_color, 0);
        lv_obj_set_style_bg_color(charging_tip_, on_color, 0);
        lv_obj_set_style_bg_opa(charging_tip_, LV_OPA_COVER, 0);
        for (int i = 0; i < 4; i++) {
            const bool on = i < bar_level;
            lv_obj_set_style_bg_color(charging_bars_[i], on ? on_color : off_color, 0);
            lv_obj_set_style_bg_opa(charging_bars_[i], LV_OPA_COVER, 0);
        }
#ifdef CONFIG_POWER_DEBUG_DISPLAY
        if (battery_percent_label_ != nullptr) {
            lv_label_set_text_fmt(battery_percent_label_, "%d%%", percent);
        }
#endif
        // 已经显示时只更新格数/数字，不重启呼吸动画（调试模式每秒刷新会抖）。
        const bool overlay_was_visible =
            !lv_obj_has_flag(charging_overlay_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(charging_overlay_);
        if (warning_banner_ != nullptr) {
            // 低电倒计时横幅要压在全屏电池浮层之上。
            lv_obj_move_foreground(warning_banner_);
        }
        lv_obj_remove_flag(charging_overlay_, LV_OBJ_FLAG_HIDDEN);
        if (!overlay_was_visible) {
            lv_anim_delete(charging_battery_, nullptr);
            lv_anim_t anim;
            lv_anim_init(&anim);
            lv_anim_set_var(&anim, charging_battery_);
            lv_anim_set_exec_cb(&anim, [](void* obj, int32_t scale) {
                lv_obj_set_style_transform_scale(static_cast<lv_obj_t*>(obj), scale, 0);
            });
            // 呼吸动画：scale 以 256 为 1.0x，这里做 0.92x~1.0x 的轻微脉动。
            // 注意别超过 256，否则放大后的图层会超出 160x160 屏并多占渲染缓冲。
            lv_anim_set_values(&anim, 236, 256);
            lv_anim_set_duration(&anim, 500);
            lv_anim_set_playback_duration(&anim, 500);
            lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&anim);
        }
        if (force) {
            // 强制动画（低电量关机）2 秒后收起；普通充电显示常驻。
            lv_timer_reset(charging_timer_);
            lv_timer_resume(charging_timer_);
        } else {
            lv_timer_pause(charging_timer_);
        }
    }

    // 聆听/说话/配网时暂时让出屏幕；解除后若仍在充电则恢复常驻电池显示。
    void SetBatteryOverlaySuppressed(bool suppressed) {
#ifdef CONFIG_POWER_DEBUG_DISPLAY
        // 电量调试显示模式：不受聆听/说话/配网影响。
        (void)suppressed;
        return;
#endif
        bool restore = false;
        int percent = 0;
        {
            DisplayLockGuard lock(this);
            if (battery_overlay_suppressed_ == suppressed) {
                return;
            }
            battery_overlay_suppressed_ = suppressed;
            if (suppressed) {
                if (!battery_animation_forced_) {
                    HideBatteryOverlayLocked();
                }
            } else if (last_battery_charging_ && last_battery_percent_ >= 0) {
                restore = true;
                percent = last_battery_percent_;
            }
        }
        if (restore) {
            PostBatteryStatus(percent, true);
        }
    }

    // --- Override all virtuals that reference SetupUI widgets ---

    void SetEmotion(const char* emotion) override {
        if (!pm_ || !emotion) return;
        app_emotion_event_t evt;
        snprintf(evt.emotion, sizeof(evt.emotion), "%s", emotion);
        pm_send_event(pm_, APP_EVT_EMOTION_CHANGE, &evt, sizeof(evt));

#ifdef CONFIG_MZ73_DUAL_LCD
        if (pm_2_) {
            pm_send_event(pm_2_, APP_EVT_EMOTION_CHANGE, &evt, sizeof(evt));
        }
#endif

#ifdef HEAD_SERVO_GPIO
        /* 发送头部舵机动作命令 */
        send_head_servo_emotion(emotion);
#endif
    }

    void SetChatMessage(const char* role, const char* content) override {
        if (!pm_ || !role || !content) return;
        app_chat_msg_t evt;
        snprintf(evt.role, sizeof(evt.role), "%s", role);
        snprintf(evt.text, sizeof(evt.text), "%s", content);
        pm_send_event(pm_, APP_EVT_CHAT_MESSAGE, &evt, sizeof(evt));
        if (chat_session_manager_ && content[0] &&
            (strcmp(role, "user") == 0 || strcmp(role, "assistant") == 0)) {
            chat_session_manager_->RecordChatMessage(role, content);
        }
    }

    void SetStatus(const char* status) override {
        if (!pm_ || !status) return;
        app_status_event_t evt;
        snprintf(evt.text, sizeof(evt.text), "%s", status);
        pm_send_event(pm_, APP_EVT_STATUS_TEXT, &evt, sizeof(evt));
    }

    void ShowNotification(const char* notification, int duration_ms = 3000) override {
        // Toast is handled externally via lv_layer_top() in mz19-dqy-s3.cc
    }

    void ShowNotification(const std::string& notification, int duration_ms = 3000) override {
        // Toast is handled externally via lv_layer_top() in mz19-dqy-s3.cc
    }

    // 配网失败等需要明确可见的告警：在顶层画一个红色横幅，自动隐藏。
    void ShowWarning(const char* message, int duration_ms = 5000) override {
        if (display_ == nullptr || message == nullptr || message[0] == '\0') {
            return;
        }
        DisplayLockGuard lock(this);
        lv_obj_t* top = lv_display_get_layer_top(display_);
        if (top == nullptr) {
            return;
        }

        if (warning_timer_ == nullptr) {
            esp_timer_create_args_t args = {};
            args.callback = [](void* arg) {
                auto* self = static_cast<PmBoardDisplay*>(arg);
                DisplayLockGuard lock(self);
                if (self->warning_banner_ != nullptr) {
                    lv_obj_delete(self->warning_banner_);
                    self->warning_banner_ = nullptr;
                }
            };
            args.arg = this;
            args.dispatch_method = ESP_TIMER_TASK;
            args.name = "warning_banner";
            args.skip_unhandled_events = true;
            if (esp_timer_create(&args, &warning_timer_) != ESP_OK) {
                warning_timer_ = nullptr;
            }
        }
        if (warning_timer_ != nullptr) {
            esp_timer_stop(warning_timer_);
        }
        if (warning_banner_ != nullptr) {
            lv_obj_delete(warning_banner_);
            warning_banner_ = nullptr;
        }

        warning_banner_ = lv_obj_create(top);
        if (warning_banner_ == nullptr) {
            return;
        }
        lv_obj_set_width(warning_banner_, width_ - 12);
        lv_obj_set_height(warning_banner_, LV_SIZE_CONTENT);
        lv_obj_align(warning_banner_, LV_ALIGN_BOTTOM_MID, 0, -10);
        lv_obj_set_style_bg_color(warning_banner_, lv_color_hex(0x8B0000), 0);
        lv_obj_set_style_bg_opa(warning_banner_, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(warning_banner_, 3, 0);
        lv_obj_set_style_border_color(warning_banner_, lv_color_hex(0xFF7070), 0);
        lv_obj_set_style_radius(warning_banner_, 8, 0);
        lv_obj_set_style_pad_all(warning_banner_, 8, 0);
        lv_obj_remove_flag(warning_banner_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(warning_banner_, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t* label = lv_label_create(warning_banner_);
        lv_label_set_text(label, message);
        lv_obj_set_style_text_font(label, APP_FONT_PUHUI_20, 0);
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(label, width_ - 28);
        lv_obj_center(label);

        lv_obj_move_foreground(warning_banner_);
        if (warning_timer_ != nullptr && duration_ms > 0) {
            esp_timer_start_once(warning_timer_,
                                 static_cast<uint64_t>(duration_ms) * 1000);
        }
    }

    // 低电倒计时：只更新文字，不重建横幅（避免每秒重建造成闪烁）。
    void UpdateWarningText(const char* message) {
        if (display_ == nullptr || message == nullptr) {
            return;
        }
        DisplayLockGuard lock(this);
        if (warning_banner_ == nullptr) {
            return;
        }
        lv_obj_t* label = lv_obj_get_child(warning_banner_, 0);
        if (label != nullptr) {
            lv_label_set_text(label, message);
        }
    }

    void HideWarning() {
        DisplayLockGuard lock(this);
        if (warning_timer_ != nullptr) {
            esp_timer_stop(warning_timer_);
        }
        if (warning_banner_ != nullptr) {
            lv_obj_delete(warning_banner_);
            warning_banner_ = nullptr;
        }
    }

    void SetTheme(Theme* theme) override {
        // Pages handle their own styling; just store the theme pointer
        current_theme_ = theme;
        Settings settings("display", true);
        settings.SetString("theme", theme->name());
    }

    void UpdateStatusBar(bool update_all = false) override {
        // No status bar — pages handle their own UI
    }

    void SetPowerSaveMode(bool on) override {
        // Just manage the PM lock; no UI widgets to update
        // if (pm_lock_) {
        //     if (on) {
        //         esp_pm_lock_release(pm_lock_);
        //     } else {
        //         esp_pm_lock_acquire(pm_lock_);
        //     }
        // }
    }

    void SetPreviewImage(std::unique_ptr<LvglImage> image) override {
        // No preview image widget — pages handle all display
    }

    bool SnapshotToJpeg(std::string& jpeg_data, int quality = 80) override {
        return false;
    }

private:
    // 电池图标几何（px），屏幕 160x160。格数画在电池身内部，不用图片素材。
    static constexpr int kBatBodyW = 88;    // 电池身宽（不含正极凸头）
    static constexpr int kBatBodyH = 48;    // 电池身高
    static constexpr int kBatBorder = 4;    // 外框线宽
    static constexpr int kBatTipW = 8;      // 正极凸头宽
    static constexpr int kBatTipH = 22;     // 正极凸头高
    static constexpr int kBatSegW = 15;     // 单格宽（4 格：4*15+3*5=75，放进 80px 内容区）
    static constexpr int kBatSegH = 28;     // 单格高
    static constexpr int kBatSegGap = 5;    // 格间距
    static constexpr int kBatSegX0 = 2;     // 首格 X（相对电池身内容区，内容区已扣掉边线）
    static constexpr int kBatSegY0 = 6;     // 首格 Y（相对电池身内容区）

    // 调用者需持有 display 锁。
    void HideBatteryOverlayLocked() {
        if (!charging_overlay_) {
            return;
        }
        lv_anim_delete(charging_battery_, nullptr);
        lv_obj_add_flag(charging_overlay_, LV_OBJ_FLAG_HIDDEN);
        if (charging_timer_) {
            lv_timer_pause(charging_timer_);
        }
    }

    pm_t* pm_ = nullptr;
    lv_obj_t* charging_overlay_ = nullptr;
    lv_obj_t* charging_battery_ = nullptr;  // 电池整体（外框 + 凸头），做呼吸动画
    lv_obj_t* charging_body_ = nullptr;     // 电池身（描边容器，内部格子挂它上面）
    lv_obj_t* charging_tip_ = nullptr;      // 正极凸头
    lv_obj_t* charging_bars_[4] = {nullptr, nullptr, nullptr, nullptr};
    lv_timer_t* charging_timer_ = nullptr;
    lv_obj_t* warning_banner_ = nullptr;
    esp_timer_handle_t warning_timer_ = nullptr;
    bool battery_animation_forced_ = false;
    bool battery_overlay_suppressed_ = false;  // 聆听/说话/配网时让出屏幕
    int last_battery_percent_ = -1;            // 最近一次充电状态下的电量
    bool last_battery_charging_ = false;
    lv_obj_t* battery_percent_label_ = nullptr;  // 调试模式下的实时百分比
    int pending_charging_percent_ = -1;
    esp_timer_handle_t idle_timer_ = nullptr;
    // 开机动画（只播一次）：盖在 lv_layer_top() 上的 boot.vpg
    lv_obj_t* boot_overlay_ = nullptr;
    esp_timer_handle_t boot_overlay_timer_ = nullptr;
    std::string startup_uuid_;
    bool uuid_shown_ = false;
    lv_obj_t* uuid_overlay_ = nullptr;
    lv_obj_t* wifi_config_uuid_overlay_ = nullptr;
    esp_timer_handle_t uuid_timer_ = nullptr;

    static void UuidTimerCallback(void* arg) {
        auto* self = static_cast<PmBoardDisplay*>(arg);
        DisplayLockGuard lock(self);
        if (self->uuid_overlay_) {
            lv_obj_delete(self->uuid_overlay_);
            self->uuid_overlay_ = nullptr;
        }
    }

    // Called with the display lock held.
    lv_obj_t* CreateUuidQrOverlay(const std::string& uuid) {
        if (uuid.empty() || !display_) return nullptr;
        auto* top = lv_display_get_layer_top(display_);
        if (!top) return nullptr;
        auto* overlay = lv_obj_create(top);
        lv_obj_set_size(overlay, width_, height_);
        lv_obj_center(overlay);
        lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(overlay, 0, 0);
        lv_obj_set_style_radius(overlay, 0, 0);
        lv_obj_set_style_pad_all(overlay, 0, 0);
        auto* qr = lv_qrcode_create(overlay);
        lv_qrcode_set_size(qr, 92);
        lv_qrcode_set_dark_color(qr, lv_color_black());
        lv_qrcode_set_light_color(qr, lv_color_white());
        lv_obj_set_style_border_width(qr, 4, 0);
        lv_obj_set_style_border_color(qr, lv_color_white(), 0);
        lv_obj_center(qr);
        if (lv_qrcode_update(qr, uuid.data(), uuid.size()) != LV_RESULT_OK) {
            lv_obj_delete(overlay);
            return nullptr;
        }
        return overlay;
    }

    // Called with display lock held, after both network startup and boot animation.
    void TryShowStartupUuidQr() {
        if (uuid_shown_ || startup_uuid_.empty() || boot_overlay_ || wifi_config_uuid_overlay_) return;
        if (!uuid_timer_) {
            esp_timer_create_args_t args = {};
            args.callback = UuidTimerCallback;
            args.arg = this;
            args.name = "startup_uuid_qr";
            if (esp_timer_create(&args, &uuid_timer_) != ESP_OK) return;
        }
        uuid_overlay_ = CreateUuidQrOverlay(startup_uuid_);
        if (!uuid_overlay_ ||
            esp_timer_start_once(uuid_timer_, 15 * 1000 * 1000ULL) != ESP_OK) {
            if (uuid_overlay_) lv_obj_delete(uuid_overlay_);
            uuid_overlay_ = nullptr;
            ESP_LOGW(TAG, "Failed to show startup UUID QR");
            return;
        }
        lv_obj_move_foreground(uuid_overlay_);
        uuid_shown_ = true;
        ESP_LOGI(TAG, "Showing device UUID QR for 15 seconds");
    }

#ifdef CONFIG_MZ73_DUAL_LCD
    esp_lcd_panel_io_handle_t panel_io_2_ = nullptr;
    esp_lcd_panel_handle_t panel_2_ = nullptr;
    lv_display_t* display_2_ = nullptr;
    pm_t* pm_2_ = nullptr;
#endif

    // ── 开机动画（只播一次）─────────────────────────────────────────
    // 把 boot.vpg 盖在最顶层播一遍，播完自动删掉，露出下面的表情页。
    // 调用者必须已持有 display 锁（构造函数里就是这么调的）。
    void StartBootAnimation() {
        lv_obj_t* top = lv_layer_top();
        if (top == nullptr) {
            return;
        }

        boot_overlay_ = lv_vpg_create(top);
        if (boot_overlay_ == nullptr) {
            ESP_LOGW(TAG, "Boot animation: create vpg object failed");
            return;
        }
        lv_obj_set_size(boot_overlay_, LV_HOR_RES, LV_VER_RES);
        lv_obj_set_pos(boot_overlay_, 0, 0);
        lv_obj_remove_flag(boot_overlay_, LV_OBJ_FLAG_SCROLLABLE);
        // 播放期间吃掉触摸，免得用户误触到下面还没露出来的表情页
        lv_obj_add_flag(boot_overlay_, LV_OBJ_FLAG_CLICKABLE);
        lv_vpg_set_one_shot(boot_overlay_, true);
        lv_vpg_set_src(boot_overlay_, &boot_vpg);

        // 从 vpg 文件头读出帧数和帧率算播放时长，末尾多留 500ms 保证最后一帧播完。
        // 头结构（小端）：magic(4) size(4) itemNum(4) fps:8 | height:12 | width:12
        const uint8_t* d = (const uint8_t*)boot_vpg.data;
        uint32_t frames = (uint32_t)d[8] | ((uint32_t)d[9] << 8) |
                          ((uint32_t)d[10] << 16) | ((uint32_t)d[11] << 24);
        uint32_t fps = d[12];
        if (frames == 0 || fps == 0) {
            frames = 1;
            fps = 1;
        }
        uint64_t duration_us = (uint64_t)frames * 1000000ULL / fps + 500000ULL;

        if (boot_overlay_timer_ == nullptr) {
            esp_timer_create_args_t timer_args = {
                .callback = &PmBoardDisplay::BootOverlayTimerCallback,
                .arg = this,
                .dispatch_method = ESP_TIMER_TASK,
                .name = "boot_overlay",
                .skip_unhandled_events = true,
            };
            esp_timer_create(&timer_args, &boot_overlay_timer_);
        }
        if (boot_overlay_timer_ != nullptr) {
            esp_timer_start_once(boot_overlay_timer_, duration_us);
        }
        ESP_LOGI(TAG, "Boot animation: %u frames @ %u fps -> %.2f s", (unsigned)frames,
                 (unsigned)fps, duration_us / 1000000.0);
    }

    static void BootOverlayTimerCallback(void* arg) {
        auto* self = static_cast<PmBoardDisplay*>(arg);
        DisplayLockGuard lock(self);
        self->StopBootAnimation();
        self->TryShowStartupUuidQr();
    }

    // 删掉开机动画层；调用者需持有 display 锁
    void StopBootAnimation() {
        if (boot_overlay_timer_ != nullptr) {
            esp_timer_stop(boot_overlay_timer_);
        }
        if (boot_overlay_ != nullptr) {
            lv_obj_delete(boot_overlay_);
            boot_overlay_ = nullptr;
            ESP_LOGI(TAG, "Boot animation finished");
        }
        if (pending_charging_percent_ >= 0) {
            const int percent = pending_charging_percent_;
            pending_charging_percent_ = -1;
            Application::GetInstance().Schedule([this, percent]() {
                PostBatteryStatus(percent, true);
            });
        }
    }

    static void IdleTimerCallback(void* arg) {
    }

    static void OnPageResult(pm_page_t *page, int action_id,
                              const void *data, size_t data_len, void *user_data) {
        (void)user_data;
        if (action_id == APP_ACTION_CHAT_TOGGLE) {
            Application::GetInstance().ToggleChatState();
        } else if (action_id == APP_ACTION_INIT_BLE_VPG) {
            PmBoardDisplay::InitBleVpg();
        }
    }

public:
    static void InitBleVpg();
    static void StartVpgDownload(const char *url);

private:
    static void OnBleVpgUrlCb(const char *url);
    static void OnVpgProgressCb(uint8_t percent, uint8_t stage);
    static void OnVpgDoneCb(const char *path, bool success);
    static void OnBleStatusCb(bool connected, bool advertising);
};

inline void PmBoardDisplay::InitBleVpg() {
    Application::GetInstance().SuspendProtocol();
    // SuspendProtocol() uses Schedule() which is async — wait for the main
    // event loop to actually destroy Protocol before init'ing BLE.
    // Without this delay, a second download can get stuck at 0% because
    // the previous Protocol hasn't fully released resources (audio channel,
    // network sockets) yet.
    vTaskDelay(pdMS_TO_TICKS(500));
    ble_vpg_receiver_init(&PmBoardDisplay::OnBleVpgUrlCb);
    ble_vpg_receiver_set_status_cb(&PmBoardDisplay::OnBleStatusCb);
    vpg_http_download_set_progress_cb(&PmBoardDisplay::OnVpgProgressCb);
    vpg_http_download_set_done_cb(&PmBoardDisplay::OnVpgDoneCb);
    app_ble_status_update(false, true);
}

inline void PmBoardDisplay::StartVpgDownload(const char *url) {
    if (!url) return;
    OnVpgProgressCb(0, 0);
    vpg_http_download(url);
}

inline void PmBoardDisplay::OnBleVpgUrlCb(const char *url) {
    if (!url) return;
    ESP_LOGI(TAG, "BLE received URL: %s", url);
    StartVpgDownload(url);
}

inline void PmBoardDisplay::OnVpgProgressCb(uint8_t percent, uint8_t stage) {
    app_vpg_dl_progress(percent, stage);
}

inline void PmBoardDisplay::OnVpgDoneCb(const char *path, bool success) {
    ESP_LOGI(TAG, "VPG done: %s, success=%d", path ? path : "null", success);
    app_vpg_dl_done(path, success, success ? 0 : 8);
    bool notified = ble_vpg_receiver_notify(success ? BLE_RESP_OK : BLE_RESP_FAIL);
    ESP_LOGI(TAG, "BLE notify result: %d", notified);
    vTaskDelay(pdMS_TO_TICKS(500));
    ble_vpg_receiver_deinit();
    Application::GetInstance().ResumeProtocol();
}

inline void PmBoardDisplay::OnBleStatusCb(bool connected, bool advertising) {
    app_ble_status_update(connected, advertising);
}
