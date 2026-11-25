#include "application.h"
#include "board.h"
#include "display.h"
#include "system_info.h"
#include "audio_codec.h"
#include "mqtt_protocol.h"
#include "websocket_protocol.h"
#ifdef CONFIG_CONNECTION_TYPE_NERTC
#include "nertc_protocol.h"
#endif
#include "assets/lang_config.h"
#include "mcp_server.h"
#include "assets.h"
#include "settings.h"
#include "time_manager.h"

#include <cstring>
#include <thread>
#include <esp_log.h>
#include <cJSON.h>
#include <driver/gpio.h>
#include <arpa/inet.h>
#include <font_awesome.h>

#include "custom_ota.h"

#define TAG "Application"

#ifdef CONFIG_STT_SIMPLIFIED_CHINESE_TO_TRADITIONAL_CHINESE
#include "stt_simplified_to_traditional.h"
#endif

static const char* const STATE_STRINGS[] = {
    "unknown",
    "starting",
    "configuring",
    "idle",
    "connecting",
    "listening",
    "speaking",
    "upgrading",
    "activating",
    "audio_testing",
    "fatal_error",
    "invalid_state"
};

// 用户说这些关键词时自动结束对话回到 idle
static bool IsExitKeyword(const std::string& text) {
    static const std::vector<std::string> keywords = {
        "再见", "拜拜", "bye", "goodbye", "byebye",
        "闭嘴", "别说了", "停下", "停止", "别吵",
        "退出", "结束", "关闭", "休息", "退下",
        "不聊了", "不说了", "够了", "好了别说了",
        "shut up", "stop", "exit", "quit",
    };
    for (const auto& kw : keywords) {
        if (text.find(kw) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// 收到退出词后等待 TTS 回复开始的兜底时长。超过这个时间还没等到回复，
// 就直接结束对话，避免一直卡在 listening。回复一旦开始，这个超时就作废
// （告别回复可能很长，不能按总时长计时）。
static constexpr int kExitTtsGuardTimeoutMs = 8000;

// 弱网检测：网络已连接时，超过该时长没有收到任何服务端响应数据
// （stt/tts/llm/语音包等），或用户语音没有成功送达服务端，判定为网络较差。
static constexpr int kWeakNetworkReplyTimeoutMs = 5000;

namespace {
struct ExitTtsGuardContext {
    Application* app;
    uint32_t generation;
};
}  // namespace

Application::Application() {
    event_group_ = xEventGroupCreate();

#if CONFIG_USE_DEVICE_AEC && CONFIG_USE_SERVER_AEC
#error "CONFIG_USE_DEVICE_AEC and CONFIG_USE_SERVER_AEC cannot be enabled at the same time"
#elif CONFIG_USE_DEVICE_AEC
    aec_mode_ = kAecOnDeviceSide;
#elif CONFIG_USE_SERVER_AEC
    aec_mode_ = kAecOnServerSide;
#else
    aec_mode_ = kAecOff;
#endif

    esp_timer_create_args_t clock_timer_args = {
        .callback = [](void* arg) {
            Application* app = (Application*)arg;
            xEventGroupSetBits(app->event_group_, MAIN_EVENT_CLOCK_TICK);
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "clock_timer",
        .skip_unhandled_events = true
    };
    esp_timer_create(&clock_timer_args, &clock_timer_handle_);
}

Application::~Application() {
    if (clock_timer_handle_ != nullptr) {
        esp_timer_stop(clock_timer_handle_);
        esp_timer_delete(clock_timer_handle_);
    }
    vEventGroupDelete(event_group_);
}

// 检查并应用资源；没有独立资源分区时，仍需加载固件内嵌的唤醒词模型。
void Application::CheckAssetsVersion() {
    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();
    auto& assets = Assets::GetInstance();

    if (!assets.partition_valid()) {
        ESP_LOGW(TAG, "Assets partition is disabled for board %s", BOARD_NAME);
#ifdef MZ95_EMBED_SR_MODELS
        if (!assets.Apply()) {
            ESP_LOGE(TAG, "Failed to initialize embedded wake word models");
        }
#endif
        return;
    }
    
    Settings settings("assets", true);
    // Check if there is a new assets need to be downloaded
    std::string download_url = settings.GetString("download_url");

    if (!download_url.empty()) {
        settings.EraseKey("download_url");

        char message[256];
        snprintf(message, sizeof(message), Lang::Strings::FOUND_NEW_ASSETS, download_url.c_str());
        Alert(Lang::Strings::LOADING_ASSETS, message, "cloud_arrow_down", Lang::Sounds::OGG_UPGRADE);
        
        // Wait for the audio service to be idle for 3 seconds
        vTaskDelay(pdMS_TO_TICKS(3000));
        SetDeviceState(kDeviceStateUpgrading);
        board.SetPowerSaveMode(false);
        display->SetChatMessage("system", Lang::Strings::PLEASE_WAIT);

        bool success = assets.Download(download_url, [display](int progress, size_t speed) -> void {
            std::thread([display, progress, speed]() {
                char buffer[32];
                snprintf(buffer, sizeof(buffer), "%d%% %uKB/s", progress, speed / 1024);
                display->SetChatMessage("system", buffer);
            }).detach();
        });

        board.SetPowerSaveMode(true);
        vTaskDelay(pdMS_TO_TICKS(1000));

        if (!success) {
            Alert(Lang::Strings::ERROR, Lang::Strings::DOWNLOAD_ASSETS_FAILED, "circle_xmark", Lang::Sounds::OGG_EXCLAMATION);
            vTaskDelay(pdMS_TO_TICKS(2000));
            return;
        }
    }

    // Apply assets
    assets.Apply();
    display->SetChatMessage("system", "");
    display->SetEmotion("neutral");
}

void Application::CheckNewVersion(Ota& ota) {
    const int MAX_RETRY = 10;
    int retry_count = 0;
    int retry_delay = 10; // 初始重试延迟为10秒

#ifdef CONFIG_USE_CUSTOM_OTA
    CustomOta custom_ota = GetCustomOta();
    custom_ota.CheckVersion();
#endif

    auto& board = Board::GetInstance();
    while (true) {
        SetDeviceState(kDeviceStateActivating);
        auto display = board.GetDisplay();
        display->SetStatus(Lang::Strings::CHECKING_NEW_VERSION);

        if (!ota.CheckVersion()) {
            retry_count++;
            if (retry_count >= MAX_RETRY) {
                ESP_LOGE(TAG, "Too many retries, exit version check");
                return;
            }

            char buffer[256];
            snprintf(buffer, sizeof(buffer), Lang::Strings::CHECK_NEW_VERSION_FAILED, retry_delay, ota.GetCheckVersionUrl().c_str());
            Alert(Lang::Strings::ERROR, buffer, "cloud_slash", Lang::Sounds::OGG_EXCLAMATION);

            ESP_LOGW(TAG, "Check new version failed, retry in %d seconds (%d/%d)", retry_delay, retry_count, MAX_RETRY);
            for (int i = 0; i < retry_delay; i++) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                if (device_state_ == kDeviceStateIdle) {
                    break;
                }
            }
            retry_delay *= 2; // 每次重试后延迟时间翻倍
            continue;
        }
        retry_count = 0;
        retry_delay = 10; // 重置重试延迟时间
#ifdef CONFIG_USE_CUSTOM_OTA
        if (ota.HasNewVersion() || (custom_ota.HasNewVersion() && custom_ota.forced())) {
            Ota *_ota = nullptr;
            if(ota.HasNewVersion()){
                _ota = &ota;
            }else{
                _ota = &custom_ota;
            }
#else
        if (ota.HasNewVersion()){
            Ota *_ota = &ota;
#endif
            if (UpgradeFirmware(*_ota)) {
                return; // This line will never be reached after reboot
            }
            // If upgrade failed, continue to normal operation (don't break, just fall through)
        }

        // No new version, mark the current version as valid
        ota.MarkCurrentVersionValid();
        if (!ota.HasActivationCode() && !ota.HasActivationChallenge()) {
            xEventGroupSetBits(event_group_, MAIN_EVENT_CHECK_NEW_VERSION_DONE);
            // Exit the loop if done checking new version
            break;
        }

        display->SetStatus(Lang::Strings::ACTIVATION);
        // Activation code is shown to the user and waiting for the user to input
        if (ota.HasActivationCode()) {
            ShowActivationCode(ota.GetActivationCode(), ota.GetActivationMessage());
        }

        // This will block the loop until the activation is done or timeout
        for (int i = 0; i < 10; ++i) {
            ESP_LOGI(TAG, "Activating... %d/%d", i + 1, 10);
            esp_err_t err = ota.Activate();
            if (err == ESP_OK) {
                xEventGroupSetBits(event_group_, MAIN_EVENT_CHECK_NEW_VERSION_DONE);
                break;
            } else if (err == ESP_ERR_TIMEOUT) {
                vTaskDelay(pdMS_TO_TICKS(3000));
            } else {
                vTaskDelay(pdMS_TO_TICKS(10000));
            }
            if (device_state_ == kDeviceStateIdle) {
                break;
            }
        }
    }
}

#ifdef CONFIG_USE_CUSTOM_OTA
void Application::CheckNewVersionForCustom() {
    
    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();
    
    CustomOta custom_ota = GetCustomOta();
    custom_ota.CheckVersion();
  
    if (custom_ota.HasNewVersion()) {
        ESP_LOGI(TAG, "has new version");
        Close();
        vTaskDelay(pdMS_TO_TICKS(200));
        Alert(Lang::Strings::OTA_UPGRADE, Lang::Strings::UPGRADING, "happy", Lang::Sounds::OGG_UPGRADE);
        // Wait for the chat state to be idle
        do {
            vTaskDelay(pdMS_TO_TICKS(3000));
        } while (GetDeviceState() != kDeviceStateIdle);

        // Use main task to do the upgrade, not cancelable
        SetDeviceState(kDeviceStateUpgrading);
        
        // display->SetIcon(FONT_AWESOME_DOWNLOAD);
        std::string message = std::string(Lang::Strings::NEW_VERSION) + custom_ota.GetFirmwareVersion();
        display->SetChatMessage("system", message.c_str());
        display->SetChatMessage("ota", "0 0");

        board.SetPowerSaveMode(false);
        audio_service_.Stop();
        vTaskDelay(pdMS_TO_TICKS(1000));

        bool upgrade_success = custom_ota.StartUpgrade([display](int progress, size_t speed) {
            char buffer[32];
            snprintf(buffer, sizeof(buffer), "%d %u", progress, static_cast<unsigned>(speed / 1024));
            display->SetChatMessage("ota", buffer);
        });

        if (!upgrade_success) {
            display->SetChatMessage("ota", "hide");
            // Upgrade failed, restart audio service and continue running
            ESP_LOGE(TAG, "Firmware upgrade failed, restarting audio service and continuing operation...");
            audio_service_.Start(); // Restart audio service
            board.SetPowerSaveMode(true); // Restore power save mode
            Alert(Lang::Strings::ERROR, Lang::Strings::UPGRADE_FAILED, "sad", Lang::Sounds::OGG_EXCLAMATION);
            vTaskDelay(pdMS_TO_TICKS(3000));
            // Continue to normal operation (don't break, just fall through)
        } else {
            // Upgrade success, reboot immediately
            ESP_LOGI(TAG, "Firmware upgrade successful, rebooting...");
            display->SetChatMessage("ota", "hide");
            display->SetChatMessage("system", "Upgrade successful, rebooting...");
            vTaskDelay(pdMS_TO_TICKS(1000)); // Brief pause to show message
            Reboot();
            return; // This line will never be reached after reboot
        }
    }else{
        ESP_LOGI(TAG, "not new version");
        Close();
        vTaskDelay(pdMS_TO_TICKS(200));
        std::string hint = Lang::Strings::VERSION;
        hint += ": ";
        hint += custom_ota.GetCurrentVersion();
        hint += "\n";
        hint += Lang::Strings::NEW_VERSION;
        hint += ": ";
        hint += custom_ota.GetFirmwareVersion();
        hint += "\n";
        // std::string_view sound;
        Alert(Lang::Strings::OTA_UPGRADE, hint.c_str(), "happy", Lang::Sounds::OGG_SUCCESS);
    }
}

void Application::StartCheckNewVersionForCustom() {
    if(custom_ota_task_is_start){
        ESP_LOGI(TAG, "NewVersionForCustom is start");
        return;
    }
    
    custom_ota_task_is_start = true;

    xTaskCreate([](void* arg) {
        Application* app = (Application*)arg;
        app->CheckNewVersionForCustom();
        app->custom_ota_task_is_start = false;
        vTaskDelete(NULL);
#ifdef CONFIG_IDF_TARGET_ESP32C2
    }, "custom_ota", 4096, this, 2, nullptr);
#else
    }, "custom_ota", 4096 * 2, this, 2, nullptr);
#endif
}
#endif

void Application::ShowActivationCode(const std::string& code, const std::string& message) {
    struct digit_sound {
        char digit;
        const std::string_view& sound;
    };
    static const std::array<digit_sound, 10> digit_sounds{{
        digit_sound{'0', Lang::Sounds::OGG_0},
        digit_sound{'1', Lang::Sounds::OGG_1}, 
        digit_sound{'2', Lang::Sounds::OGG_2},
        digit_sound{'3', Lang::Sounds::OGG_3},
        digit_sound{'4', Lang::Sounds::OGG_4},
        digit_sound{'5', Lang::Sounds::OGG_5},
        digit_sound{'6', Lang::Sounds::OGG_6},
        digit_sound{'7', Lang::Sounds::OGG_7},
        digit_sound{'8', Lang::Sounds::OGG_8},
        digit_sound{'9', Lang::Sounds::OGG_9}
    }};

    // This sentence uses 9KB of SRAM, so we need to wait for it to finish
    Alert(Lang::Strings::ACTIVATION, message.c_str(), "link", Lang::Sounds::OGG_ACTIVATION);

    for (const auto& digit : code) {
        auto it = std::find_if(digit_sounds.begin(), digit_sounds.end(),
            [digit](const digit_sound& ds) { return ds.digit == digit; });
        if (it != digit_sounds.end()) {
            audio_service_.PlaySound(it->sound);
        }
    }
}

void Application::Alert(const char* status, const char* message, const char* emotion, const std::string_view& sound) {
    ESP_LOGW(TAG, "Alert [%s] %s: %s", emotion, status, message);
    auto display = Board::GetInstance().GetDisplay();
    display->SetStatus(status);
    display->SetEmotion(emotion);
    display->SetChatMessage("system", message);
    if (!sound.empty()) {
        audio_service_.PlaySound(sound);
    }
}

void Application::DismissAlert() {
    if (device_state_ == kDeviceStateIdle) {
        auto display = Board::GetInstance().GetDisplay();
        display->SetStatus(Lang::Strings::STANDBY);
        display->SetEmotion("neutral");
        display->SetChatMessage("system", "");
    }
}

void Application::ToggleChatState(std::string greeting_request) {
    if (shutdown_requested_.load()) return;
    if (device_state_ == kDeviceStateActivating) {
        SetDeviceState(kDeviceStateIdle);
        return;
    } 
#ifdef CONFIG_USE_AUDIO_TEST
    else if (device_state_ == kDeviceStateWifiConfiguring) {
        audio_service_.EnableAudioTesting(true);
        SetDeviceState(kDeviceStateAudioTesting);
        return;
    } else if (device_state_ == kDeviceStateAudioTesting) {
        audio_service_.EnableAudioTesting(false);
        SetDeviceState(kDeviceStateWifiConfiguring);
        return;
    }
#endif

    if (!protocol_) {
        ESP_LOGE(TAG, "Protocol not initialized");
        return;
    }

    if (device_state_ == kDeviceStateIdle) {
        suppress_reconnect_ = false;  // User-initiated new conversation
        CancelExitAfterTts();         // 新会话，作废上一轮「再见」的等待
        Schedule([this, greeting_request = std::move(greeting_request)]() {
            if (!protocol_->IsAudioChannelOpened()) {
                SetDeviceState(kDeviceStateConnecting);
                if (!protocol_->OpenAudioChannel()) {
                    return;
                }
            }

            SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
            if (!greeting_request.empty() && GetDeviceState() == kDeviceStateListening) {
                // The server routes non-wake-word text in listen/detect to chat.
                protocol_->SendWakeWordDetected(greeting_request);
            }
        });
    } else if (device_state_ == kDeviceStateSpeaking) {
        Schedule([this]() {
            AbortSpeaking(kAbortReasonNone);
        });
    } else if (device_state_ == kDeviceStateListening) {
        Schedule([this]() {
            suppress_reconnect_ = true;  // User-initiated close, don't auto-reconnect
            protocol_->CloseAudioChannel();
        });
    }
}

void Application::StartListening() {
    if (shutdown_requested_.load()) return;
    if (device_state_ == kDeviceStateActivating) {
        SetDeviceState(kDeviceStateIdle);
        return;
    } else if (device_state_ == kDeviceStateWifiConfiguring) {
        audio_service_.EnableAudioTesting(true);
        SetDeviceState(kDeviceStateAudioTesting);
        return;
    }

    if (!protocol_) {
        ESP_LOGE(TAG, "Protocol not initialized");
        return;
    }
    
    if (device_state_ == kDeviceStateIdle) {
        Schedule([this]() {
            if (!protocol_->IsAudioChannelOpened()) {
                SetDeviceState(kDeviceStateConnecting);
                if (!protocol_->OpenAudioChannel()) {
                    return;
                }
            }

            SetListeningMode(kListeningModeManualStop);
        });
    } else if (device_state_ == kDeviceStateSpeaking) {
        Schedule([this]() {
            AbortSpeaking(kAbortReasonNone);
            SetListeningMode(kListeningModeManualStop);
        });
    }
}

void Application::StopListening() {
    if (shutdown_requested_.load()) return;
    if (device_state_ == kDeviceStateAudioTesting) {
        audio_service_.EnableAudioTesting(false);
        SetDeviceState(kDeviceStateWifiConfiguring);
        return;
    }

    const std::array<int, 3> valid_states = {
        kDeviceStateListening,
        kDeviceStateSpeaking,
        kDeviceStateIdle,
    };
    // If not valid, do nothing
    if (std::find(valid_states.begin(), valid_states.end(), device_state_) == valid_states.end()) {
        return;
    }

    Schedule([this]() {
        if (device_state_ == kDeviceStateListening) {
            suppress_reconnect_ = true;  // User-initiated stop, don't auto-reconnect
            protocol_->SendStopListening();
            SetDeviceState(kDeviceStateIdle);
        }
    });
}

void Application::Start() {
    auto& time_manager = TimeManager::GetInstance();
    time_manager.LoadTimeSettings();
    Assets::GetInstance().Apply();

    auto& board = Board::GetInstance();
    SetDeviceState(kDeviceStateStarting);

    /* Setup the display */
    auto display = board.GetDisplay();

    // Print board name/version info
    display->SetChatMessage("system", SystemInfo::GetUserAgent().c_str());

    /* Setup the audio service */
    auto codec = board.GetAudioCodec();
    audio_service_.Initialize(codec);
    audio_service_.Start();

    // 板级开机自检（如低电量告警）。返回 false 表示板级已接管启动
    // 流程（例如正在播报低电量提醒并关机），不要再联网/配网。
    if (!board.OnAudioServiceReady()) {
        ESP_LOGW(TAG, "Board took over startup after audio service ready");
        return;
    }

    // MZ95 先完成开机播报，再启动网络及配网提示音。
    if (std::strcmp(BOARD_TYPE, "mz95-v1.0") == 0 &&
        (esp_reset_reason() == ESP_RST_POWERON ||
         esp_reset_reason() == ESP_RST_DEEPSLEEP)) {
        audio_service_.PlaySound(Lang::Sounds::OGG_POWER_ON);
        if (audio_service_.WaitForPlayCompletion(2500)) {
            vTaskDelay(pdMS_TO_TICKS(150));
        }
    }

    AudioServiceCallbacks callbacks;
    callbacks.on_send_queue_available = [this]() {
        xEventGroupSetBits(event_group_, MAIN_EVENT_SEND_AUDIO);
    };
    callbacks.on_wake_word_detected = [this](const std::string& wake_word) {
        xEventGroupSetBits(event_group_, MAIN_EVENT_WAKE_WORD_DETECTED);
    };
    callbacks.on_vad_change = [this](bool speaking) {
        xEventGroupSetBits(event_group_, MAIN_EVENT_VAD_CHANGE);
    };
    audio_service_.SetCallbacks(callbacks);

    // Start the main event loop task with priority 3
    xTaskCreate([](void* arg) {
        ((Application*)arg)->MainEventLoop();
        vTaskDelete(NULL);
    }, "main_event_loop", 2048 * 4, this, 3, &main_event_loop_task_handle_);

    /* Start the clock timer to update the status bar */
    esp_timer_start_periodic(clock_timer_handle_, 1000000);

    /* Wait for the network to be ready */
    board.StartNetwork();

    // Update the status bar immediately to show the network state
    display->UpdateStatusBar(true);

    // Check for new assets version
    CheckAssetsVersion();

    // Check for new firmware version or get the MQTT broker address
    Ota ota;
    CheckNewVersion(ota);

    // Initialize the protocol
    display->SetStatus(Lang::Strings::LOADING_PROTOCOL);

    // Add MCP common tools before initializing the protocol
    auto& mcp_server = McpServer::GetInstance();
    mcp_server.AddCommonTools();
    mcp_server.AddUserOnlyTools();

#ifdef CONFIG_CONNECTION_TYPE_NERTC
    ESP_LOGI(TAG, "Using NERTC protocol for mz73-s3-sm");
    protocol_ = std::make_unique<NeRtcProtocol>();
#else
#ifdef CONFIG_CONNECTION_FORCE_FIXED_WEBSOCKET
    protocol_ = std::make_unique<WebsocketProtocol>();
#else
    if (ota.HasMqttConfig()) {
        protocol_ = std::make_unique<MqttProtocol>();
    } else if (ota.HasWebsocketConfig()) {
        protocol_ = std::make_unique<WebsocketProtocol>();
    } else {
        ESP_LOGW(TAG, "No protocol specified in the OTA config, using MQTT");
        protocol_ = std::make_unique<MqttProtocol>();
    }
#endif
#endif

    protocol_->OnConnected([this]() {
        DismissAlert();
    });

    protocol_->OnNetworkError([this](const std::string& message) {
        last_error_message_ = message;
        xEventGroupSetBits(event_group_, MAIN_EVENT_ERROR);
    });
    protocol_->OnIncomingAudio([this](std::unique_ptr<AudioStreamPacket> packet) {
        // 收到服务端语音包，说明网络有响应，立即取消弱网计时。
        ClearVoiceReplyWatchdog();
        if (!shutdown_requested_.load() && device_state_ == kDeviceStateSpeaking && !aborted_) {
            audio_service_.PushPacketToDecodeQueue(std::move(packet));
        }
    });
    protocol_->OnAudioChannelOpened([this, codec, &board]() {
        board.SetPowerSaveMode(false);
        if (protocol_->server_sample_rate() != codec->output_sample_rate()) {
            ESP_LOGW(TAG, "Server sample rate %d does not match device output sample rate %d, resampling may cause distortion",
                protocol_->server_sample_rate(), codec->output_sample_rate());
        }
    });
    protocol_->OnAudioChannelClosed([this, &board]() {
        board.SetPowerSaveMode(true);
        Schedule([this]() {
            if (shutdown_requested_.load()) return;
            auto display = Board::GetInstance().GetDisplay();
            display->SetChatMessage("system", "");
            // 通道已关，退出词的等待状态一并清掉
            CancelExitAfterTts();
            // If channel closed unexpectedly during active conversation, reconnect after drain delay
            if ((device_state_ == kDeviceStateListening || device_state_ == kDeviceStateSpeaking) && !suppress_reconnect_) {
                ESP_LOGW(TAG, "Audio channel closed unexpectedly, draining queue then reconnecting...");
                SetDeviceState(kDeviceStateIdle);  // Stop audio generation, let queue drain naturally

                // Spawn one-shot task: wait for queue to drain, then reconnect
                xTaskCreate([](void* arg) {
                    vTaskDelay(pdMS_TO_TICKS(2000));  // Let audio queue drain before reconnect
                    auto& app = Application::GetInstance();
                    if (app.GetDeviceState() == kDeviceStateIdle) {
                        app.Schedule([]() {
                            Application::GetInstance().ToggleChatState();
                        });
                    }
                    vTaskDelete(NULL);
                }, "reconnect_delay", 2048, NULL, 2, NULL);
                return;
            }
            SetDeviceState(kDeviceStateIdle);
        });
    });
    protocol_->OnIncomingJson([this, display](const cJSON* root) {
        if (shutdown_requested_.load()) return;
        // Parse JSON data
        auto type = cJSON_GetObjectItem(root, "type");
        if (strcmp(type->valuestring, "tts") == 0) {
            auto state = cJSON_GetObjectItem(root, "state");
            if (strcmp(state->valuestring, "start") == 0) {
                // A new TTS stream supersedes any previous drain wait.
                tts_playback_draining_.store(false);
                Schedule([this]() {
                    if (shutdown_requested_.load()) return;
                    aborted_ = false;
                    OnTtsReplyStarted();
                    if (device_state_ == kDeviceStateIdle || device_state_ == kDeviceStateListening) {
                        audio_service_.ResetDecoder();
                        SetDeviceState(kDeviceStateSpeaking);
#if (defined(CONFIG_SPEAKING_FIRST_MUTE_TIME) && CONFIG_SPEAKING_FIRST_MUTE_TIME > 0)
                        audio_service_.PushMuteAudio(CONFIG_SPEAKING_FIRST_MUTE_TIME);
#endif
                    }
                });
            } else if (strcmp(state->valuestring, "stop") == 0) {
                // NetEase can deliver tts.stop while the last decoded PCM is
                // still queued in AudioService, and VB6824 forwards PCM to
                // its UART asynchronously. Keep the speaking state until
                // the queues have drained so late tail frames are accepted
                // and played instead of being dropped at the state boundary.
                if (!tts_playback_draining_.exchange(true)) {
                    std::thread([this]() {
                        constexpr int kDrainTimeoutMs = 2000;
                        constexpr int kPollIntervalMs = 20;
                        constexpr int kCodecTailGuardMs = 180;
                        int waited_ms = 0;
                        while (!audio_service_.IsIdle() && waited_ms < kDrainTimeoutMs) {
                            vTaskDelay(pdMS_TO_TICKS(kPollIntervalMs));
                            waited_ms += kPollIntervalMs;
                        }
                        // IsIdle() observes the application queues. Keep a
                        // short guard for the VB6824 UART/output ringbuffer.
                        vTaskDelay(pdMS_TO_TICKS(kCodecTailGuardMs));
                        Schedule([this]() {
                            if (!tts_playback_draining_.load()) {
                                return;
                            }
                            tts_playback_draining_.store(false);
                            // 「再见」之后等的就是这段回复：播完直接回 idle，不再进 listening
                            if (FinishExitAfterTts()) {
                                return;
                            }
                            ESP_LOGI(TAG, "TTS playback drained; switching to listening");
                            if (device_state_ == kDeviceStateSpeaking) {
                                if (listening_mode_ == kListeningModeManualStop) {
                                    SetDeviceState(kDeviceStateIdle);
                                } else {
                                    SetDeviceState(kDeviceStateListening);
                                }
                            }
                        });
                    }).detach();
                }
            } else if (strcmp(state->valuestring, "sentence_start") == 0) {
                auto text = cJSON_GetObjectItem(root, "text");
                if (cJSON_IsString(text)) {
                    ESP_LOGI(TAG, "<< %s", text->valuestring);
                    Schedule([this, display, message = std::string(text->valuestring)]() {
                        if (device_state_ == kDeviceStateListening ||
                            device_state_ == kDeviceStateConnecting ||
                            device_state_ == kDeviceStateIdle) {
                            ESP_LOGW(TAG, "TTS sentence_start arrived before tts start, auto switching to speaking");
                            SetDeviceState(kDeviceStateSpeaking);
                        }
                        display->SetChatMessage("assistant", message.c_str());
                    });
                }
            }
        } else if (strcmp(type->valuestring, "stt") == 0) {
            auto text = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(text)) {
                ESP_LOGI(TAG, ">> %s", text->valuestring);
                Schedule([this, display, message = std::string(text->valuestring)]() {
#ifdef CONFIG_STT_SIMPLIFIED_CHINESE_TO_TRADITIONAL_CHINESE
                    std::string temp = message;
                    if(SttSimplifiedToTraditional::GetInstance()->Translate(temp,temp)){
                        display->SetChatMessage("user", temp.c_str());
                    }else{
                        display->SetChatMessage("user", message.c_str());
                    }
#else
                    display->SetChatMessage("user", message.c_str());
#endif
                    // 检查用户是否说了退出关键词：不立刻挂断，先等智能体的
                    // TTS 回复播完，再回 idle（见 FinishExitAfterTts）。
                    // 注意这里不能 AbortSpeaking()：abort 会把 aborted_ 置位，
                    // 使随后的告别回复音频在 OnIncomingAudio 里被丢掉（变成无声）。
                    if (IsExitKeyword(message)) {
                        ESP_LOGI(TAG, "Exit keyword detected: %s, closing after the TTS reply", message.c_str());
                        OnExitKeywordDetected();
                    } else if (!message.empty()) {
                        // 服务端已完成识别，开始等待语音回复；超时且 Wi-Fi 弱时提示弱网。
                        // 空文本（纯静音）不算一次有效请求，不能因此启动弱网计时。
                        StartVoiceReplyWatchdog();
                    }
                });
            }
        } else if (strcmp(type->valuestring, "llm") == 0) {
            auto emotion = cJSON_GetObjectItem(root, "emotion");
            if (cJSON_IsString(emotion)) {
                Schedule([this, display, emotion_str = std::string(emotion->valuestring)]() {
                    display->SetEmotion(emotion_str.c_str());
                });
            }
        } else if (strcmp(type->valuestring, "mcp") == 0) {
            auto payload = cJSON_GetObjectItem(root, "payload");
            if (cJSON_IsObject(payload)) {
                McpServer::GetInstance().ParseMessage(payload);
            }
        } else if (strcmp(type->valuestring, "system") == 0) {
            auto command = cJSON_GetObjectItem(root, "command");
            if (cJSON_IsString(command)) {
                ESP_LOGI(TAG, "System command: %s", command->valuestring);
                if (strcmp(command->valuestring, "reboot") == 0) {
                    // Do a reboot if user requests a OTA update
                    Schedule([this]() {
                        Reboot();
                    });
                } else {
                    ESP_LOGW(TAG, "Unknown system command: %s", command->valuestring);
                }
            }
        } else if (strcmp(type->valuestring, "alert") == 0) {
            auto status = cJSON_GetObjectItem(root, "status");
            auto message = cJSON_GetObjectItem(root, "message");
            auto emotion = cJSON_GetObjectItem(root, "emotion");
            if (cJSON_IsString(status) && cJSON_IsString(message) && cJSON_IsString(emotion)) {
                Alert(status->valuestring, message->valuestring, emotion->valuestring, Lang::Sounds::OGG_VIBRATION);
            } else {
                ESP_LOGW(TAG, "Alert command requires status, message and emotion");
            }
#if CONFIG_RECEIVE_CUSTOM_MESSAGE
        } else if (strcmp(type->valuestring, "custom") == 0) {
            auto payload = cJSON_GetObjectItem(root, "payload");
            ESP_LOGI(TAG, "Received custom message: %s", cJSON_PrintUnformatted(root));
            if (cJSON_IsObject(payload)) {
                Schedule([this, display, payload_str = std::string(cJSON_PrintUnformatted(payload))]() {
                    display->SetChatMessage("system", payload_str.c_str());
                });
            } else {
                ESP_LOGW(TAG, "Invalid custom message format: missing payload");
            }
#endif
        } else {
            ESP_LOGW(TAG, "Unknown message type: %s", type->valuestring);
        }
    });
    bool protocol_started = protocol_->Start();

    SystemInfo::PrintHeapStats();
    SetDeviceState(kDeviceStateIdle);

    has_server_time_ = ota.HasServerTime();
    if (protocol_started) {
        std::string message = std::string(Lang::Strings::VERSION) + ota.GetCurrentVersion();
        display->ShowNotification(message.c_str());
        display->SetChatMessage("system", "");
        // Play the success sound to indicate the device is ready
        audio_service_.PlaySound(Lang::Sounds::OGG_SUCCESS);
    }
    
#ifdef CONFIG_START_CHAT_ON_POWER_ON
    Schedule([this](){
        vTaskDelay(pdMS_TO_TICKS(2000));
        WakeWordInvoke("你好");
    });
#endif

    // Print heap stats
    SystemInfo::PrintHeapStats();
}

void Application::Close() {
    if (device_state_ == kDeviceStateActivating) {
        SetDeviceState(kDeviceStateIdle);
        return;
    }

    if (!protocol_) {
        ESP_LOGE(TAG, "Protocol not initialized");
        return;
    }

    Schedule([this]() {
        suppress_reconnect_ = true;  // Deliberate close
        protocol_->CloseAudioChannel();
    });
}

void Application::OnClockTimer() {
    clock_ticks_++;

    auto display = Board::GetInstance().GetDisplay();
    display->UpdateStatusBar();

    // Print the debug info every 10 seconds
    if (clock_ticks_ % 10 == 0) {
        // SystemInfo::PrintTaskCpuUsage(pdMS_TO_TICKS(1000));
        // SystemInfo::PrintTaskList();
        SystemInfo::PrintHeapStats();
    }
}

// Add a async task to MainLoop
void Application::Schedule(std::function<void()> callback) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        main_tasks_.push_back(std::move(callback));
    }
    xEventGroupSetBits(event_group_, MAIN_EVENT_SCHEDULE);
}

// The Main Event Loop controls the chat state and websocket connection
// If other tasks need to access the websocket or chat state,
// they should use Schedule to call this function
void Application::MainEventLoop() {
    auto audio_send_queue_ = xQueueCreate(128, sizeof(AudioStreamPacket*));
    xTaskCreate(
        [](void *arg) {
          Application &app = Application::GetInstance();
          auto audio_send_queue_ = static_cast<QueueHandle_t*>(arg);
          AudioStreamPacket *raw_packet;
          while (true) {
            if (xQueueReceive(*audio_send_queue_, &raw_packet,
                              pdMS_TO_TICKS(200)) == pdTRUE) {
              // 重新包装为 unique_ptr 确保自动内存管理
              std::unique_ptr<AudioStreamPacket> packet(raw_packet);
              // Drop stale packets when channel is not ready to avoid
              // repeatedly failing sends and blocking real-time traffic.
              if (!app.protocol_ || !app.protocol_->IsAudioChannelOpened()) {
                continue;
              }
              if (!app.protocol_->SendAudio(std::move(packet))) {
                // 用户语音没有成功发出去：让弱网看门狗在下一 tick 开始计时。
                app.audio_send_failed_.store(true);
                static int64_t last_send_fail_log_us = 0;
                int64_t now_us = esp_timer_get_time();
                if (now_us - last_send_fail_log_us >= 1000000) {
                  last_send_fail_log_us = now_us;
                  ESP_LOGE(TAG, "Failed to send audio packet");
                }
              }
            } else {
              vTaskDelay(pdMS_TO_TICKS(60));
            }
          }
        },
        "audio_send", 1024 * 6, &audio_send_queue_, 2, NULL);
    while (true) {
        auto bits = xEventGroupWaitBits(event_group_, MAIN_EVENT_SCHEDULE |
            MAIN_EVENT_SEND_AUDIO |
            MAIN_EVENT_WAKE_WORD_DETECTED |
            MAIN_EVENT_VAD_CHANGE |
            MAIN_EVENT_CLOCK_TICK |
            MAIN_EVENT_ERROR, pdTRUE, pdFALSE, portMAX_DELAY);

        if (bits & MAIN_EVENT_ERROR) {
            // Auto-reconnect: retry opening audio channel instead of going idle permanently
            static int error_retry_count = 0;
            if (error_retry_count < 5 && device_state_ != kDeviceStateIdle) {
                error_retry_count++;
                ESP_LOGW(TAG, "Network error, retry %d/5: %s", error_retry_count, last_error_message_.c_str());
                vTaskDelay(pdMS_TO_TICKS(3000));
                if (protocol_ && !protocol_->IsAudioChannelOpened()) {
                    SetDeviceState(kDeviceStateConnecting);
                    if (protocol_->OpenAudioChannel()) {
                        error_retry_count = 0;
                        SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
                        continue;
                    }
                }
                SetDeviceState(kDeviceStateIdle);
            } else {
                error_retry_count = 0;
                SetDeviceState(kDeviceStateIdle);
                Alert(Lang::Strings::ERROR, last_error_message_.c_str(), "circle_xmark", Lang::Sounds::OGG_EXCLAMATION);
            }
        }

        if (bits & MAIN_EVENT_SEND_AUDIO) {
            // 入队不允许阻塞：网络拥塞时 audio_send 队列满，若这里阻塞 60ms/
            // 包，主循环会长时间卡住，按键、时钟 tick、弱网检测都无法执行。
            // 非阻塞入队 + 丢弃旧包，保证事件循环始终能及时返回。
            while (auto packet = audio_service_.PopPacketFromSendQueue()) {
                if (audio_send_queue_ != nullptr) {
                    AudioStreamPacket *raw_packet = packet.release();
                    BaseType_t result = xQueueSend(audio_send_queue_, &raw_packet, 0);
                    if (result != pdTRUE) {
                        audio_send_failed_.store(true);
                        static int64_t last_drop_log_us = 0;
                        int64_t now_us = esp_timer_get_time();
                        if (now_us - last_drop_log_us >= 1000000) {
                            last_drop_log_us = now_us;
                            ESP_LOGW(TAG, "Audio send queue full, dropping packet");
                        }
                        delete raw_packet;
                    }
                }
            }
        }

        if (bits & MAIN_EVENT_WAKE_WORD_DETECTED) {
            OnWakeWordDetected();
        }

        if (bits & MAIN_EVENT_VAD_CHANGE) {
            if (device_state_ == kDeviceStateListening) {
                auto led = Board::GetInstance().GetLed();
                led->OnStateChanged();
                // VAD 可用的板子：用户说完（VAD 由 speech 变 silence）后开始
                // 等语音回复；设备 AEC 关闭 VAD 时由上面的 stt 事件兜底。
                if (audio_service_.IsVoiceDetected()) {
                    ClearVoiceReplyWatchdog();
                } else {
                    StartVoiceReplyWatchdog();
                }
            }
        }

        if (bits & MAIN_EVENT_SCHEDULE) {
            std::unique_lock<std::mutex> lock(mutex_);
            auto tasks = std::move(main_tasks_);
            lock.unlock();
            for (auto& task : tasks) {
                task();
            }
        }

        if (bits & MAIN_EVENT_CLOCK_TICK) {
            clock_ticks_++;
            auto display = Board::GetInstance().GetDisplay();
            display->UpdateStatusBar();

            // 已连接网络但长时间没有服务端响应 -> 弱网提示音
            CheckWeakNetworkTimeout();

            // Print the debug info every 10 seconds
            if (clock_ticks_ % 10 == 0) {
                // SystemInfo::PrintTaskCpuUsage(pdMS_TO_TICKS(1000));
                // SystemInfo::PrintTaskList();
                SystemInfo::PrintHeapStats();
            }
        }
    }
}

void Application::OnWakeWordDetected() {
    if (shutdown_requested_.load()) return;
    if (!protocol_) {
        return;
    }

    if (device_state_ == kDeviceStateIdle) {
        suppress_reconnect_ = false;  // User-initiated new conversation, allow reconnect on failure
        CancelExitAfterTts();         // 新会话，作废上一轮「再见」的等待
        audio_service_.EncodeWakeWord();

        if (!protocol_->IsAudioChannelOpened()) {
            SetDeviceState(kDeviceStateConnecting);
            if (!protocol_->OpenAudioChannel()) {
                audio_service_.EnableWakeWordDetection(true);
                return;
            }
        }

        auto wake_word = audio_service_.GetLastWakeWord();
        ESP_LOGI(TAG, "Wake word detected: %s", wake_word.c_str());
#if CONFIG_SEND_WAKE_WORD_DATA
        // Encode and send the wake word data to the server
        while (auto packet = audio_service_.PopWakeWordPacket()) {
            protocol_->SendAudio(std::move(packet));
        }
        // Set the chat state to wake word detected
        protocol_->SendWakeWordDetected(wake_word);
        SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
#else
        SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
        // Play the pop up sound to indicate the wake word is detected
        audio_service_.PlaySound(Lang::Sounds::OGG_POPUP);
#endif
    } else if (device_state_ == kDeviceStateSpeaking) {
        AbortSpeaking(kAbortReasonWakeWordDetected);
    } else if (device_state_ == kDeviceStateActivating) {
        SetDeviceState(kDeviceStateIdle);
    }
}

void Application::AbortSpeaking(AbortReason reason) {
    ESP_LOGI(TAG, "Abort speaking");
    if (aborted_) {
        SetDeviceState(kDeviceStateListening);
    } else {
        aborted_ = true;
        protocol_->SendAbortSpeaking(reason);
    }
}

// ── 退出词（「再见」等）：等智能体的 TTS 回复播完，再回到 idle ──────────────

void Application::CancelExitAfterTts() {
    await_exit_tts_ = false;
    exit_tts_started_ = false;
    exit_tts_generation_++;  // 让已经排队的兜底超时失效
}

void Application::CloseForExitKeyword() {
    CancelExitAfterTts();
    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        protocol_->CloseAudioChannel();
    } else {
        SetDeviceState(kDeviceStateIdle);
    }
}

void Application::OnExitKeywordDetected() {
    ESP_LOGI(TAG, "Exit keyword: waiting for the TTS reply before going idle");
    ClearVoiceReplyWatchdog();
    await_exit_tts_ = true;
    exit_tts_started_ = false;
    suppress_reconnect_ = true;  // 退出后不自动重连
    uint32_t generation = ++exit_tts_generation_;

    // 兜底：服务端也可能什么都不回，超时后照样收尾，避免卡在 listening。
    auto* ctx = new ExitTtsGuardContext{this, generation};
    xTaskCreate([](void* arg) {
        auto* guard = static_cast<ExitTtsGuardContext*>(arg);
        Application* app = guard->app;
        uint32_t generation = guard->generation;
        delete guard;
        vTaskDelay(pdMS_TO_TICKS(kExitTtsGuardTimeoutMs));
        app->Schedule([app, generation]() {
            app->OnExitTtsGuardTimeout(generation);
        });
        vTaskDelete(NULL);
    }, "exit_tts_guard", 3072, ctx, 2, NULL);
}

void Application::OnTtsReplyStarted() {
    if (!await_exit_tts_) {
        return;
    }
    // 回复已经来了，之后播多久都有可能，兜底超时不再适用。
    exit_tts_started_ = true;
}

bool Application::FinishExitAfterTts() {
    if (!await_exit_tts_ || !exit_tts_started_) {
        return false;
    }
    ESP_LOGI(TAG, "Exit keyword: TTS reply drained, going idle");
    CloseForExitKeyword();
    return true;
}

void Application::OnExitTtsGuardTimeout(uint32_t generation) {
    // 已被收尾、属于上一轮会话、或回复已经在播 —— 都不需要处理
    if (generation != exit_tts_generation_ || !await_exit_tts_ || exit_tts_started_) {
        return;
    }
    ESP_LOGW(TAG, "Exit keyword: no TTS reply within %d ms, going idle anyway", kExitTtsGuardTimeoutMs);
    CloseForExitKeyword();
}

void Application::SetListeningMode(ListeningMode mode) {
    listening_mode_ = mode;
    // 新一轮聆听开始，清掉上一轮残留的弱网计时；本轮要等用户真正开口
    // 或语音发送失败后才重新启动。
    ClearVoiceReplyWatchdog();
    SetDeviceState(kDeviceStateListening);
    // 注意：这里不能启动弱网计时。单击按键从待机唤醒时也会走到这里，
    // 用户可能还没来得及说话；如果此时开始 5 秒计时，就会在没有任何
    // 用户语音的情况下误报弱网。弱网计时改为在检测到用户真正开口
    // （VAD 结束/STT 返回）或语音发送失败后再启动。
}

void Application::SetDeviceState(DeviceState state) {
    if (device_state_ == state) {
        return;
    }
    if (shutdown_requested_.load()) return;
    
    clock_ticks_ = 0;
    auto previous_state = device_state_;
    device_state_ = state;
    // 弱网计时只应在“已经向服务端发出请求、正在等回复”时存在。
    // 进入 listening 代表新一轮刚开始，用户还没开口，必须清掉上一轮
    // 可能残留的计时，避免单击唤醒后沿用旧计时立刻误报弱网。
    if (state != kDeviceStateSpeaking) {
        ClearVoiceReplyWatchdog();
    }
    ESP_LOGI(TAG, "STATE: %s", STATE_STRINGS[device_state_]);

    // Send the state change event
    DeviceStateEventManager::GetInstance().PostStateChangeEvent(previous_state, state);

    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();
    auto led = board.GetLed();
    led->OnStateChanged();
    board.OnStateChanged();
    switch (state) {
        case kDeviceStateUnknown:
        case kDeviceStateIdle:
            display->SetStatus(Lang::Strings::STANDBY);
            display->SetEmotion("neutral");
            audio_service_.EnableVoiceProcessing(false);
            audio_service_.EnableWakeWordDetection(true);
            board.SetPowerSaveMode(true);
            break;
        case kDeviceStateConnecting:
            display->SetStatus(Lang::Strings::CONNECTING);
            display->SetEmotion("neutral");
            display->SetChatMessage("system", "");
            break;
        case kDeviceStateListening:
            display->SetStatus(Lang::Strings::LISTENING);
            display->SetEmotion("listening");
            board.SetPowerSaveMode(false);

            // Make sure the audio processor is running
            if (!audio_service_.IsAudioProcessorRunning()) {
                // Send the start listening command
                protocol_->SendStartListening(listening_mode_);
                audio_service_.EnableVoiceProcessing(true);
                audio_service_.EnableWakeWordDetection(false);
            }
            break;
        case kDeviceStateSpeaking:
            display->SetStatus(Lang::Strings::SPEAKING);
            board.SetPowerSaveMode(false);

            if (listening_mode_ != kListeningModeRealtime) {
                audio_service_.EnableVoiceProcessing(false);
                // Only AFE wake word can be detected in speaking mode
                audio_service_.EnableWakeWordDetection(audio_service_.IsAfeWakeWord());
            }
            audio_service_.ResetDecoder();
            break;
        default:
            // Do nothing
            break;
    }

    // speaking 状态下等待服务端语音包时启动 5 秒网络响应计时。
    // 真正的音频包到达时会立即 ClearVoiceReplyWatchdog()。
    // listening 状态不在这里启动：单击按键唤醒后用户可能还没说话，
    // 此时不能开始计时；用户真正开口后由 VAD 结束、stt 或发送失败触发。
    if (state == kDeviceStateSpeaking) {
        StartVoiceReplyWatchdog();
    }
}

void Application::Reboot() {
    ESP_LOGI(TAG, "Rebooting...");
    // Disconnect the audio channel
    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        protocol_->CloseAudioChannel();
    }
    protocol_.reset();
    audio_service_.Stop();

    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

void Application::SuspendProtocol() {
    ESP_LOGI(TAG, "Suspending protocol for BLE VPG transfer");
    Schedule([this]() {
        if (protocol_ && protocol_->IsAudioChannelOpened()) {
            protocol_->CloseAudioChannel();
        }
        if (protocol_) {
            protocol_.reset();
        }
        SetDeviceState(kDeviceStateIdle);
    });
}

void Application::ResumeProtocol() {
    ESP_LOGI(TAG, "Resuming protocol after BLE VPG transfer");
    Schedule([this]() {
        if (protocol_) {
            ESP_LOGW(TAG, "Protocol already exists, skip resume");
            return;
        }

        Ota ota;
        CheckNewVersion(ota);

#ifdef CONFIG_CONNECTION_FORCE_FIXED_WEBSOCKET
        protocol_ = std::make_unique<WebsocketProtocol>();
#else
        if (ota.HasMqttConfig()) {
            protocol_ = std::make_unique<MqttProtocol>();
        } else if (ota.HasWebsocketConfig()) {
            protocol_ = std::make_unique<WebsocketProtocol>();
        } else {
            protocol_ = std::make_unique<MqttProtocol>();
        }
#endif

        auto& board = Board::GetInstance();
        auto codec = board.GetAudioCodec();
        auto display = board.GetDisplay();

        protocol_->OnConnected([this]() {
            DismissAlert();
        });

        protocol_->OnNetworkError([this](const std::string& message) {
            last_error_message_ = message;
            xEventGroupSetBits(event_group_, MAIN_EVENT_ERROR);
        });

        protocol_->OnIncomingAudio([this](std::unique_ptr<AudioStreamPacket> packet) {
            // 收到服务端语音包，说明网络有响应，立即取消弱网计时。
            ClearVoiceReplyWatchdog();
            if (!shutdown_requested_.load() && device_state_ == kDeviceStateSpeaking && !aborted_) {
                audio_service_.PushPacketToDecodeQueue(std::move(packet));
            }
        });

        protocol_->OnAudioChannelOpened([this, codec, &board]() {
            board.SetPowerSaveMode(false);
            if (protocol_->server_sample_rate() != codec->output_sample_rate()) {
                ESP_LOGW(TAG, "Server sample rate %d does not match device output sample rate %d, resampling may cause distortion",
                    protocol_->server_sample_rate(), codec->output_sample_rate());
            }
        });

        protocol_->OnAudioChannelClosed([this, &board]() {
            board.SetPowerSaveMode(true);
            Schedule([this]() {
                if (shutdown_requested_.load()) return;
                auto display = Board::GetInstance().GetDisplay();
                display->SetChatMessage("system", "");
                SetDeviceState(kDeviceStateIdle);
            });
        });

        protocol_->OnIncomingJson([this, display](const cJSON* root) {
            if (shutdown_requested_.load()) return;
            auto type = cJSON_GetObjectItem(root, "type");
            if (strcmp(type->valuestring, "tts") == 0) {
                auto state = cJSON_GetObjectItem(root, "state");
                if (strcmp(state->valuestring, "start") == 0) {
                    // A new TTS stream supersedes any previous drain wait.
                    tts_playback_draining_.store(false);
                    Schedule([this]() {
                        if (shutdown_requested_.load()) return;
                        aborted_ = false;
                        OnTtsReplyStarted();
                        if (device_state_ == kDeviceStateIdle || device_state_ == kDeviceStateListening) {
                            audio_service_.ResetDecoder();
                            SetDeviceState(kDeviceStateSpeaking);
#if (defined(CONFIG_SPEAKING_FIRST_MUTE_TIME) && CONFIG_SPEAKING_FIRST_MUTE_TIME > 0)
                            audio_service_.PushMuteAudio(CONFIG_SPEAKING_FIRST_MUTE_TIME);
#endif
                        }
                    });
                } else if (strcmp(state->valuestring, "stop") == 0) {
                    // Drain TTS playback before listening (VB6824 tail guard)
                    if (!tts_playback_draining_.exchange(true)) {
                        std::thread([this]() {
                            constexpr int kDrainTimeoutMs = 2000;
                            constexpr int kPollIntervalMs = 20;
                            constexpr int kCodecTailGuardMs = 180;
                            int waited_ms = 0;
                            while (!audio_service_.IsIdle() && waited_ms < kDrainTimeoutMs) {
                                vTaskDelay(pdMS_TO_TICKS(kPollIntervalMs));
                                waited_ms += kPollIntervalMs;
                            }
                            vTaskDelay(pdMS_TO_TICKS(kCodecTailGuardMs));
                            Schedule([this]() {
                                if (!tts_playback_draining_.load()) {
                                    return;
                                }
                                tts_playback_draining_.store(false);
                                // 「再见」之后等的就是这段回复：播完直接回 idle，不再进 listening
                                if (FinishExitAfterTts()) {
                                    return;
                                }
                                ESP_LOGI(TAG, "TTS playback drained; switching to listening");
                                if (device_state_ == kDeviceStateSpeaking) {
                                    if (listening_mode_ == kListeningModeManualStop) {
                                        SetDeviceState(kDeviceStateIdle);
                                    } else {
                                        SetDeviceState(kDeviceStateListening);
                                    }
                                }
                            });
                        }).detach();
                    }
                } else if (strcmp(state->valuestring, "sentence_start") == 0) {
                    auto text = cJSON_GetObjectItem(root, "text");
                    if (cJSON_IsString(text)) {
                        ESP_LOGI(TAG, "<< %s", text->valuestring);
                        Schedule([this, display, message = std::string(text->valuestring)]() {
                            if (device_state_ == kDeviceStateListening ||
                                device_state_ == kDeviceStateConnecting ||
                                device_state_ == kDeviceStateIdle) {
                                SetDeviceState(kDeviceStateSpeaking);
                            }
                            display->SetChatMessage("assistant", message.c_str());
                        });
                    }
                }
            } else if (strcmp(type->valuestring, "stt") == 0) {
                auto text = cJSON_GetObjectItem(root, "text");
                if (cJSON_IsString(text)) {
                    ESP_LOGI(TAG, ">> %s", text->valuestring);
                    Schedule([this, display, message = std::string(text->valuestring)]() {
#ifdef CONFIG_STT_SIMPLIFIED_CHINESE_TO_TRADITIONAL_CHINESE
                        std::string temp = message;
                        if(SttSimplifiedToTraditional::GetInstance()->Translate(temp,temp)){
                            display->SetChatMessage("user", temp.c_str());
                        }else{
                            display->SetChatMessage("user", message.c_str());
                        }
#else
                        display->SetChatMessage("user", message.c_str());
#endif
                        // 与 Start() 里的处理保持一致：退出词先等 TTS 回复再回 idle
                        if (IsExitKeyword(message)) {
                            ESP_LOGI(TAG, "Exit keyword detected: %s, closing after the TTS reply", message.c_str());
                            OnExitKeywordDetected();
                        } else if (!message.empty()) {
                            // 服务端已完成识别，开始等待语音回复；超时且 Wi-Fi 弱时提示弱网。
                            // 空文本（纯静音）不算一次有效请求，不能因此启动弱网计时。
                            StartVoiceReplyWatchdog();
                        }
                    });
                }
            } else if (strcmp(type->valuestring, "llm") == 0) {
                auto emotion = cJSON_GetObjectItem(root, "emotion");
                if (cJSON_IsString(emotion)) {
                    Schedule([this, display, emotion_str = std::string(emotion->valuestring)]() {
                        display->SetEmotion(emotion_str.c_str());
                    });
                }
            } else if (strcmp(type->valuestring, "mcp") == 0) {
                auto payload = cJSON_GetObjectItem(root, "payload");
                if (cJSON_IsObject(payload)) {
                    McpServer::GetInstance().ParseMessage(payload);
                }
            } else if (strcmp(type->valuestring, "system") == 0) {
                auto command = cJSON_GetObjectItem(root, "command");
                if (cJSON_IsString(command)) {
                    ESP_LOGI(TAG, "System command: %s", command->valuestring);
                    if (strcmp(command->valuestring, "reboot") == 0) {
                        Schedule([this]() {
                            Reboot();
                        });
                    }
                }
            } else if (strcmp(type->valuestring, "alert") == 0) {
                auto status = cJSON_GetObjectItem(root, "status");
                auto message = cJSON_GetObjectItem(root, "message");
                auto emotion = cJSON_GetObjectItem(root, "emotion");
                if (cJSON_IsString(status) && cJSON_IsString(message) && cJSON_IsString(emotion)) {
                    Alert(status->valuestring, message->valuestring, emotion->valuestring, Lang::Sounds::OGG_VIBRATION);
                }
#if CONFIG_RECEIVE_CUSTOM_MESSAGE
            } else if (strcmp(type->valuestring, "custom") == 0) {
                auto payload = cJSON_GetObjectItem(root, "payload");
                if (cJSON_IsObject(payload)) {
                    Schedule([this, display, payload_str = std::string(cJSON_PrintUnformatted(payload))]() {
                        display->SetChatMessage("system", payload_str.c_str());
                    });
                }
#endif
            }
        });

        protocol_->Start();
        ESP_LOGI(TAG, "Protocol resumed and started");
    });
}

bool Application::UpgradeFirmware(Ota& ota, const std::string& url) {
    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();
    
    // Use provided URL or get from OTA object
    std::string upgrade_url = url.empty() ? ota.GetFirmwareUrl() : url;
    std::string version_info = url.empty() ? ota.GetFirmwareVersion() : "(Manual upgrade)";
    
    // Close audio channel if it's open
    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        ESP_LOGI(TAG, "Closing audio channel before firmware upgrade");
        protocol_->CloseAudioChannel();
    }
    ESP_LOGI(TAG, "Starting firmware upgrade from URL: %s", upgrade_url.c_str());
    
    Alert(Lang::Strings::OTA_UPGRADE, Lang::Strings::UPGRADING, "download", Lang::Sounds::OGG_UPGRADE);
    vTaskDelay(pdMS_TO_TICKS(3000));

    SetDeviceState(kDeviceStateUpgrading);
    
    std::string message = std::string(Lang::Strings::NEW_VERSION) + version_info;
    display->SetChatMessage("system", message.c_str());
    display->SetChatMessage("ota", "0 0");

    board.SetPowerSaveMode(false);
    audio_service_.Stop();
    vTaskDelay(pdMS_TO_TICKS(1000));

    bool upgrade_success = ota.StartUpgradeFromUrl(upgrade_url, [display](int progress, size_t speed) {
        char buffer[32];
        snprintf(buffer, sizeof(buffer), "%d %u", progress, static_cast<unsigned>(speed / 1024));
        display->SetChatMessage("ota", buffer);
    });

    if (!upgrade_success) {
        display->SetChatMessage("ota", "hide");
        // Upgrade failed, restart audio service and continue running
        ESP_LOGE(TAG, "Firmware upgrade failed, restarting audio service and continuing operation...");
        audio_service_.Start(); // Restart audio service
        board.SetPowerSaveMode(true); // Restore power save mode
        Alert(Lang::Strings::ERROR, Lang::Strings::UPGRADE_FAILED, "circle_xmark", Lang::Sounds::OGG_EXCLAMATION);
        vTaskDelay(pdMS_TO_TICKS(3000));
        return false;
    } else {
        // Upgrade success, reboot immediately
        ESP_LOGI(TAG, "Firmware upgrade successful, rebooting...");
        display->SetChatMessage("ota", "hide");
        display->SetChatMessage("system", "Upgrade successful, rebooting...");
        vTaskDelay(pdMS_TO_TICKS(1000)); // Brief pause to show message
        Reboot();
        return true;
    }
}

void Application::PlayHere(void) {
    Schedule([this]() {
        audio_service_.PlaySound(Lang::Sounds::OGG_POPUP);
    });
}

void Application::StartListeningAndPlayHere(void) {
    if (device_state_ == kDeviceStateIdle) {
        ToggleChatState();
        PlayHere();
    } else if (device_state_ == kDeviceStateSpeaking) {
        aborted_ = true;
        PlayHere();
        Schedule([this]() {
            AbortSpeaking(kAbortReasonNone);
        });
    } else if (device_state_ == kDeviceStateListening) {   
        PlayHere();
    }
}

void Application::WakeWordInvoke(const std::string& wake_word) {
    if (shutdown_requested_.load()) return;
    if (device_state_ == kDeviceStateIdle) {
        ToggleChatState();
        Schedule([this, wake_word]() {
            if (protocol_) {
                auto packet = audio_service_.GetMutePacket();
                protocol_->SendAudio(std::move(packet));

                protocol_->SendWakeWordDetected(wake_word); 
            }
        }); 
    } else if (device_state_ == kDeviceStateSpeaking) {
        Schedule([this]() {
            AbortSpeaking(kAbortReasonNone);
        });
    } else if (device_state_ == kDeviceStateListening) {   
        // Re-trigger wake-word event while already listening so the
        // conversation can restart reliably without requiring a key press.
        Schedule([this, wake_word]() {
            if (!protocol_) {
                return;
            }
            if (!protocol_->IsAudioChannelOpened()) {
                SetDeviceState(kDeviceStateConnecting);
                if (!protocol_->OpenAudioChannel()) {
                    return;
                }
                SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
            }
            auto packet = audio_service_.GetMutePacket();
            protocol_->SendAudio(std::move(packet));
            protocol_->SendWakeWordDetected(wake_word);
        });
    }

    // // 使用OnWakeWordDetected()的逻辑
    // if (!protocol_) {
    //     return;
    // }

    // if (device_state_ == kDeviceStateIdle) {
    //     if (!protocol_->IsAudioChannelOpened()) {
    //         SetDeviceState(kDeviceStateConnecting);
    //         if (!protocol_->OpenAudioChannel()) {
    //             return;
    //         }
    //     }
    //     // 防止服务器还没拿到设备的UDP fd导致没有声音回复
    //     auto packet = audio_service_.GetMutePacket();
    //     protocol_->SendAudio(std::move(packet));
    //     // 发送唤醒词
    //     ESP_LOGI(TAG, "Wake word detected: %s", wake_word.c_str());
    //     protocol_->SendWakeWordDetected(wake_word);
    //     SetListeningMode(aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime);
    //     // audio_service_.PlaySound(Lang::Sounds::OGG_POPUP);
    // } else if (device_state_ == kDeviceStateSpeaking) {
    //     AbortSpeaking(kAbortReasonWakeWordDetected);
    // } else if (device_state_ == kDeviceStateActivating) {
    //     SetDeviceState(kDeviceStateIdle);
    // }
}

bool Application::CanEnterSleepMode() {

#ifdef CONFIG_SLEEP_MODE_IGNORE_WIFI_STATUS 
    // Do not enter sleep mode if the device is in starting or wifi configuring state
    if (device_state_ == kDeviceStateStarting || device_state_ == kDeviceStateWifiConfiguring) {
        return true;
    }
#endif

    if (device_state_ != kDeviceStateIdle) {
        return false;
    }

    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        return false;
    }

    if (!audio_service_.IsIdle()) {
        return false;
    }

    // Now it is safe to enter sleep mode
    return true;
}

void Application::SendMcpMessage(const std::string& payload) {
    if (protocol_ == nullptr) {
        return;
    }

    // Make sure you are using main thread to send MCP message
    if (xTaskGetCurrentTaskHandle() == main_event_loop_task_handle_) {
        protocol_->SendMcpMessage(payload);
    } else {
        Schedule([this, payload = std::move(payload)]() {
            protocol_->SendMcpMessage(payload);
        });
    }
}

void Application::SetAecMode(AecMode mode, bool notification) {
    aec_mode_ = mode;
    Schedule([this, notification]() {
        auto& board = Board::GetInstance();
        auto display = board.GetDisplay();
        switch (aec_mode_) {
        case kAecOff:
            audio_service_.EnableDeviceAec(false);
            if (notification) {
                display->ShowNotification(Lang::Strings::RTC_MODE_OFF);
            }
            break;
        case kAecOnServerSide:
            audio_service_.EnableDeviceAec(false);
            if (notification) {
                display->ShowNotification(Lang::Strings::RTC_MODE_ON);
            }
            break;
        case kAecOnDeviceSide:
            audio_service_.EnableDeviceAec(true);
            if (notification) {
                display->ShowNotification(Lang::Strings::RTC_MODE_ON);
            }
            break;
        }

        // If the AEC mode is changed, close the audio channel
        if (protocol_ && protocol_->IsAudioChannelOpened()) {
            protocol_->CloseAudioChannel();
        }
    });
}

void Application::PlaySound(const std::string_view& ogg) {
    if (shutdown_requested_.load()) return;
    audio_service_.PlaySound(ogg);
}

// ── 弱网检测 ────────────────────────────────────────────────────────────
// 触发条件：网络已连接（音频通道已打开），且本轮已经检测到用户开口
//（VAD 结束或 STT 返回）或语音发送失败后，在 listening / speaking 状态下
// 超过 kWeakNetworkReplyTimeoutMs 没有收到服务端语音包。
// 单击按键唤醒只进入 listening，不算一次请求，不会启动计时。
// 只有 tts.start / sentence_start 文本不算真正响应；必须是音频包才清除计时。
// 不再判断 Wi-Fi RSSI。
void Application::StartVoiceReplyWatchdog() {
    if (shutdown_requested_.load() || await_exit_tts_) {
        return;
    }
    if (device_state_ != kDeviceStateListening &&
        device_state_ != kDeviceStateSpeaking) {
        return;
    }
    if (!protocol_ || !protocol_->IsAudioChannelOpened()) {
        return;
    }
    weak_network_watchdog_active_ = true;
    weak_network_alert_sent_ = false;
    weak_network_watchdog_start_ = std::chrono::steady_clock::now();
    ESP_LOGI(TAG, "Voice reply watchdog started (network response timeout)");
}

void Application::ClearVoiceReplyWatchdog() {
    if (weak_network_watchdog_active_) {
        weak_network_watchdog_active_ = false;
        weak_network_alert_sent_ = false;
        ESP_LOGD(TAG, "Voice reply watchdog cleared");
    }
    audio_send_failed_.store(false);
}

void Application::CheckWeakNetworkTimeout() {
    // 发送队列满或 SendAudio 失败：说明本机语音可能没送到服务端。
    // 下一 tick 主动开始 5 秒弱网计时（已有计时则不重置）。
    if (audio_send_failed_.exchange(false) && !weak_network_watchdog_active_) {
        StartVoiceReplyWatchdog();
    }

    if (!weak_network_watchdog_active_ || weak_network_alert_sent_) {
        return;
    }
    if (shutdown_requested_.load() ||
        (device_state_ != kDeviceStateListening &&
         device_state_ != kDeviceStateSpeaking)) {
        ClearVoiceReplyWatchdog();
        return;
    }
    if (await_exit_tts_) {
        ClearVoiceReplyWatchdog();
        return;
    }
    if (!protocol_ || !protocol_->IsAudioChannelOpened()) {
        ClearVoiceReplyWatchdog();
        return;
    }

    // VAD 可用的板子上，用户还在说话时不算“无响应”，持续顺延计时。
    if (audio_service_.IsVoiceDetected()) {
        weak_network_watchdog_start_ = std::chrono::steady_clock::now();
        return;
    }

    // 收到服务端语音包时，OnIncomingAudio 回调会 ClearVoiceReplyWatchdog()。
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - weak_network_watchdog_start_)
                          .count();
    if (elapsed_ms < kWeakNetworkReplyTimeoutMs) {
        return;
    }
    // 超时判定期间刚好收到服务端数据时不再提示。
    if (!weak_network_watchdog_active_.load()) {
        return;
    }

    weak_network_alert_sent_ = true;
    ESP_LOGW(TAG,
             "No server response for %lld ms while network is connected, playing weak-network prompt",
             static_cast<long long>(elapsed_ms));

    auto display = Board::GetInstance().GetDisplay();
    if (display != nullptr) {
        display->ShowNotification(Lang::Strings::WEAK_NETWORK, 5000);
    }
    // 丢掉可能残留的旧 TTS 音频，保证弱网提示能立即播出来。
    audio_service_.ResetDecoder();
    PlaySound(Lang::Sounds::OGG_WEAK_NETWORK);

    // 网络已经卡死时，继续留在 speaking/listening 只会让状态和旧通道
    // 一起卡住。提示音发出后主动结束本轮会话并关闭旧通道，用户按键/唤醒
    // 会重新建立连接；网络恢复后也能正常开始下一轮对话。
    suppress_reconnect_ = true;
    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        protocol_->CloseAudioChannel();
    }
    SetDeviceState(kDeviceStateIdle);
}

// 关机阶段只保留提示音；延迟到达的 TTS 事件和状态切换均不能恢复聊天。
void Application::BeginShutdown(const std::string_view& sound) {
    if (shutdown_requested_.exchange(true)) return;
    tts_playback_draining_.store(false);
    ClearVoiceReplyWatchdog();
    audio_service_.PlayShutdownSound(sound);
}

void Application::DeInitAudioService() {
    audio_service_.DeInitialize();
}

void Application::InitAudioService() {
    audio_service_.DeInitialize();
}

bool Application::AudioServiceIsInit() {
    return audio_service_.IsInitialize();
}


#if defined(CONFIG_VB6824_OTA_SUPPORT) && CONFIG_VB6824_OTA_SUPPORT == 1
void Application::ShowOtaInfo(const std::string& code,const std::string& ip) {
    Schedule([this]() {
        if(device_state_ != kDeviceStateActivating && device_state_ != kDeviceStateIdle && protocol_ != nullptr) {
            protocol_->CloseAudioChannel();
        }
    });
    vTaskDelay(pdMS_TO_TICKS(600));
    if (device_state_ != kDeviceStateIdle) {
        ESP_LOGW(TAG, "ShowOtaInfo, device_state_:%s != kDeviceStateIdle", STATE_STRINGS[device_state_]);
        Schedule([this, code, ip](){
            this->ShowOtaInfo(code, ip);
        });
        return;
    }
    if(protocol_ != nullptr) {    
        Schedule([this]() {
            protocol_.reset();
            protocol_ = nullptr;
            
        });
        vTaskDelay(pdMS_TO_TICKS(100));
        Schedule([this, code, ip](){
            this->ShowOtaInfo(code, ip);
        });
        return;
    }
    
    audio_service_.ResetDecoder();
    ESP_LOGW(TAG,"DEV CODE:%s ip:%s", code.c_str(), ip.c_str());
    struct digit_sound {
        char digit;
        const std::string_view& sound;
    };
    static const std::array<digit_sound, 10> digit_sounds{{
        digit_sound{'0', Lang::Sounds::OGG_0},
        digit_sound{'1', Lang::Sounds::OGG_1}, 
        digit_sound{'2', Lang::Sounds::OGG_2},
        digit_sound{'3', Lang::Sounds::OGG_3},
        digit_sound{'4', Lang::Sounds::OGG_4},
        digit_sound{'5', Lang::Sounds::OGG_5},
        digit_sound{'6', Lang::Sounds::OGG_6},
        digit_sound{'7', Lang::Sounds::OGG_7},
        digit_sound{'8', Lang::Sounds::OGG_8},
        digit_sound{'9', Lang::Sounds::OGG_9}
    }};

    Schedule([this,code,ip](){
        auto display = Board::GetInstance().GetDisplay();
        std::string message;
        if (ip.empty()) {
            message = "浏览器访问\nhttp://vbota.esp32.cn/vbota\n设备码:"+code;
        } else {
            message = "浏览器访问\nhttp://vbota.esp32.cn/vbota\n或\nhttp://"+ip+"\n设备码:"+code;
        }
        
        display->SetStatus("升级模式");
        display->SetChatMessage("system", message.c_str());
        PlaySound(Lang::Sounds::OGG_START_OTA);
        for (const auto& digit : code) {
            auto it = std::find_if(digit_sounds.begin(), digit_sounds.end(),
                [digit](const digit_sound& ds) { return ds.digit == digit; });
            if (it != digit_sounds.end()) {
                PlaySound(it->sound);
            }
        }
    });
}
#endif

void Application::SendChatText(const std::string &text) {
    if (shutdown_requested_.load()) return;
  if (protocol_ == nullptr) {
    return;
  }
  if (protocol_->IsAudioChannelOpened()==false) {
    protocol_->OpenAudioChannel();
  }
//   if (device_state_ == kDeviceStateIdle) {
//     ToggleChatState();
//   } else 
  if (device_state_ == kDeviceStateSpeaking) {
    Schedule([this]() { AbortSpeaking(kAbortReasonNone); });
  }
  char *text_str = (char*)malloc(strlen(text.c_str()) + 1);//防止被释放
  strcpy(text_str, text.c_str());
  xTaskCreate(
      [](void *arg) {
        auto text_str = (const char*)arg;
        auto &app = Application::GetInstance();
        // // 检查是否成功切换到listening状态(最多检查5次)
        // for (int i = 0; i < 5; i++) {
        //   auto device_state = app.GetDeviceState();
        //   if (device_state == kDeviceStateListening) {
        //     break;
        //   }
        //   vTaskDelay(pdMS_TO_TICKS(60));
        // }
        // 发送文本
        app.Schedule([text_str]() {
          auto &app = Application::GetInstance();
          auto &protocol_ = app.protocol_;
          auto &audio_service_ = app.audio_service_;
          if (protocol_) {
            auto codec = Board::GetInstance().GetAudioCodec();
            //   codec->EnableInput(true);
            //   codec->EnableOutput(true);
            auto packet = audio_service_.GetMutePacket();
            protocol_->SendAudio(std::move(packet));
            auto json = cJSON_CreateObject();
            cJSON_AddStringToObject(json, "type", "listen");
            cJSON_AddStringToObject(json, "state", "detect");
            cJSON_AddStringToObject(json, "text", text_str);
            cJSON_GetStringValue(json);
            auto json_str = cJSON_Print(json);
            ESP_LOGI(TAG, "send chat text json:%s", json_str);
            protocol_->SendText(std::string(json_str));
            cJSON_Delete(json);
            free((void*)text_str);// 释放内存
          }
        });
        vTaskDelete(NULL);
      },
      "send_chat_text", 1024 * 4, (void*)text_str, 5, NULL);
}
