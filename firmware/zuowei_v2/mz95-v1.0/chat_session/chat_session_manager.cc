#include "chat_session_manager.h"
#include "../mcp_auth.h"
#include "../mcp_network.h"
#include "wifi_board.h"
#include <wifi_station.h>
#include <esp_log.h>
#include <algorithm>
#include <time.h>
#include <sys/time.h>
#include <cJSON.h>

#define TAG "ChatSessionManager"

/**
 * @brief 构造函数 - 初始化会话管理器
 * @param mcp_server_base MCP服务器的基础URL地址
 * @param auth_token 来自板型 config.h 的固定共享 Token，仅用于 Authorization 请求头，禁止记录。
 */
ChatSessionManager::ChatSessionManager(const std::string& mcp_server_base, const std::string& auth_token)
    : mcp_server_base_(mcp_server_base), auth_token_(auth_token) {
    if (auth_token_.empty()) {
        ESP_LOGE(TAG, "Device MCP Bearer Token 未配置，聊天同步将被拒绝");
    }
}

/**
 * @brief 析构函数 - 清理资源并关闭会话管理器
 */
ChatSessionManager::~ChatSessionManager() {
    Shutdown();
}

/**
 * @brief 初始化会话管理器 - 启动后台同步任务
 */
void ChatSessionManager::Initialize() {
    ESP_LOGI(TAG, "初始化会话管理器");
    stopping_ = false;
    StartSyncTask();
    ++active_tasks_;
    if (xTaskCreate(RecordTask, "chat_record", 6144, this, 2, nullptr) != pdPASS) {
        --active_tasks_;
        ESP_LOGE(TAG, "Cannot start chat recorder");
    }
}

/**
 * @brief 关闭会话管理器 - 停止同步任务并结束当前会话
 */
void ChatSessionManager::Shutdown() {
    ESP_LOGI(TAG, "关闭会话管理器");
    stopping_ = true;
    StopSyncTask();
    EndChatSession();
}

/**
 * @brief 启动聊天同步后台任务
 * 任务每5秒执行一次，负责将缓存的消息同步到MCP服务器
 */
void ChatSessionManager::StartSyncTask() {
    if (chat_sync_task_handle_ == nullptr) {
        ++active_tasks_;
        if (xTaskCreate(ChatSyncTask, "chat_sync", 6144, this, 2, &chat_sync_task_handle_) != pdPASS) --active_tasks_;
        ESP_LOGI(TAG, "聊天同步任务已启动");
    }
}

/**
 * @brief 停止聊天同步后台任务
 */
void ChatSessionManager::StopSyncTask() {
    stopping_ = true;
    while (active_tasks_.load() != 0) vTaskDelay(pdMS_TO_TICKS(20));
    chat_sync_task_handle_ = nullptr;
}

/**
 * @brief 生成会话ID - 使用时间戳生成唯一的会话标识符
 * @return 格式为 "sess_时间戳" 的会话ID字符串
 */
std::string ChatSessionManager::GenerateSessionId() {
    char session_id[32];
    snprintf(session_id, sizeof(session_id), "sess_%ld", (long)time(NULL));
    return std::string(session_id);
}

/**
 * @brief 开始新会话 - 向MCP服务器请求创建新会话
 * 如果网络不可用，则降级使用本地生成的会话ID
 * @return 会话ID字符串（来自服务器或本地生成）
 */
std::string ChatSessionManager::StartNewSession() {
    try {
        auto network = GetDeviceMcpWifiNetwork();
        if (!network) {
            ESP_LOGW(TAG, "网络未就绪，无法开始新会话");
            return GenerateSessionId();  // 降级：使用本地生成的 ID
        }

        auto http = network->CreateHttp(5);
        if (!http) {
            return GenerateSessionId();
        }

        std::string device_id = Board::GetInstance().GetUuid();

        // 构造请求
        cJSON* request = cJSON_CreateObject();
        cJSON_AddStringToObject(request, "device_id", device_id.c_str());

        char* json_str = cJSON_PrintUnformatted(request);
        std::string body(json_str);
        cJSON_free(json_str);
        cJSON_Delete(request);

        http->SetTimeout(5000);
        http->SetHeader("Content-Type", "application/json");
        ApplyDeviceMcpAuthorization(*http, auth_token_);
        http->SetContent(std::move(body));

        std::string url = mcp_server_base_ + "/api/chat/session/start";
        if (!http->Open("POST", url)) {
            ESP_LOGW(TAG, "无法连接到 MCP 服务");
            return GenerateSessionId();
        }

        int status_code = http->GetStatusCode();
        std::string response = http->ReadAll();
        http->Close();

        if (status_code == 200) {
            // 解析响应获取 session_id
            cJSON* resp_json = cJSON_Parse(response.c_str());
            if (resp_json) {
                cJSON* success = cJSON_GetObjectItem(resp_json, "success");
                cJSON* session_id = cJSON_GetObjectItem(resp_json, "session_id");

                if (success && cJSON_IsTrue(success) && session_id && cJSON_IsString(session_id)) {
                    std::string new_session_id = session_id->valuestring;
                    ESP_LOGI(TAG, "✓ 新会话创建成功: %s (旧会话已自动结束)", new_session_id.c_str());
                    cJSON_Delete(resp_json);
                    return new_session_id;
                }
                cJSON_Delete(resp_json);
            }
        }

        if (IsDeviceMcpAuthenticationFailure(status_code)) {
            ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
        }
        ESP_LOGW(TAG, "创建会话失败，使用本地 ID");
        return GenerateSessionId();

    } catch (...) {
        ESP_LOGE(TAG, "开始新会话异常");
        return GenerateSessionId();
    }
}

/**
 * @brief 远程结束当前会话 - 通知MCP服务器结束会话并生成总结
 * @return true=成功结束, false=失败或无活跃会话
 */
bool ChatSessionManager::EndCurrentSessionRemote() {
    if (current_session_id_.empty()) {
        ESP_LOGW(TAG, "没有活跃的会话");
        return false;
    }

    try {
        auto network = GetDeviceMcpWifiNetwork();
        if (!network) {
            ESP_LOGW(TAG, "网络未就绪，无法结束会话");
            return false;
        }

        auto http = network->CreateHttp(5);
        if (!http) {
            return false;
        }

        std::string device_id = Board::GetInstance().GetUuid();

        // 构造请求
        cJSON* request = cJSON_CreateObject();
        cJSON_AddStringToObject(request, "device_id", device_id.c_str());
        cJSON_AddStringToObject(request, "session_id", current_session_id_.c_str());

        char* json_str = cJSON_PrintUnformatted(request);
        std::string body(json_str);
        cJSON_free(json_str);
        cJSON_Delete(request);

        http->SetTimeout(5000);
        http->SetHeader("Content-Type", "application/json");
        ApplyDeviceMcpAuthorization(*http, auth_token_);
        http->SetContent(std::move(body));

        std::string url = mcp_server_base_ + "/api/chat/session/end";
        if (!http->Open("POST", url)) {
            ESP_LOGW(TAG, "无法连接到 MCP 服务");
            return false;
        }

        int status_code = http->GetStatusCode();
        std::string response = http->ReadAll();
        http->Close();

        if (status_code == 200) {
            ESP_LOGI(TAG, "✓ 会话已结束: %s (总结生成中...)", current_session_id_.c_str());
            return true;
        }

        if (IsDeviceMcpAuthenticationFailure(status_code)) {
            ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
        }
        ESP_LOGW(TAG, "结束会话失败: HTTP %d", status_code);
        return false;

    } catch (...) {
        ESP_LOGE(TAG, "结束会话异常");
        return false;
    }
}

/**
 * @brief 将聊天消息加入队列 - 核心消息处理方法
 * 
 * 功能说明：
 * 1. 自动创建新会话（如果不存在）
 * 2. 智能消息合并（相同角色5秒内的消息会合并）
 * 3. 线程安全的队列操作
 * 4. 防止会话结束时的消息干扰
 * 
 * @param role 消息角色 ("user" 或 "assistant")
 * @param content 消息内容
 */
void ChatSessionManager::QueueChatMessage(const std::string& role, const std::string& content) {
    if (!chat_sync_enabled_ || content.empty()) return;

    // 如果会话正在结束，拒绝新消息（包括助手的告别语）
    if (session_ending_in_progress_.load()) {
        ESP_LOGW(TAG, "[消息拒绝] 会话正在结束，拒绝新消息: [%s] %s", 
                 role.c_str(), content.substr(0, 30).c_str());
        return;
    }

    std::lock_guard<std::mutex> lock(chat_queue_mutex_);

    // 如果没有会话 ID，创建一个新的（调用 MCP 服务）
    if (current_session_id_.empty()) {
        current_session_id_ = StartNewSession();  // 调用 MCP 服务创建会话
        current_session_msg_count_ = 0;
        ESP_LOGI(TAG, "新会话开始: %s", current_session_id_.c_str());
    }

    int64_t now_ms = (int64_t)time(NULL) * 1000;
    int64_t time_since_last_append = now_ms - last_message_append_time_;

    // 打印时间戳调试信息
    time_t now_sec = time(NULL);
    struct tm timeinfo;
    localtime_r(&now_sec, &timeinfo);
    char time_str[64];
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &timeinfo);
    ESP_LOGI(TAG, "[时间戳] time(NULL)=%ld, 毫秒=%ld, 本地时间=%s", 
             (long)now_sec, (long)now_ms, time_str);

    // 获取动态合并超时时间
    int merge_timeout = GetMergeTimeout(role);

    // 判断是否应该合并消息：
    // 1. 角色相同（都是 assistant 或都是 user）
    // 2. 距离上次追加时间不超过动态超时时间
    // 3. 队列不为空
    // 4. 如果是完整句子，不合并（开始新消息）
    bool should_merge = !chat_message_queue_.empty() &&
                       chat_message_queue_.back().session_id == current_session_id_ &&
                       chat_message_queue_.back().role == role &&
                       chat_message_queue_.back().retry_count == 0 &&
                       role == last_message_role_ &&
                       time_since_last_append < merge_timeout &&
                       !IsCompleteSentence(chat_message_queue_.back().content);

    ESP_LOGI(TAG, "[消息合并] role=%s, last_role=%s, queue_empty=%d, time_diff=%ld ms, timeout=%d ms, should_merge=%d",
             role.c_str(), last_message_role_.c_str(), 
             chat_message_queue_.empty() ? 1 : 0,
             (long)time_since_last_append, merge_timeout, should_merge ? 1 : 0);

    if (should_merge) {
        // 合并到最后一条消息
        auto& last_msg = chat_message_queue_.back();
        size_t old_length = last_msg.content.length();

        // 如果内容不是以空格或标点结尾，添加空格
        // 检查是否以常见标点符号结尾（包括中文标点）
        bool ends_with_punctuation = false;
        if (!last_msg.content.empty()) {
            char last_char = last_msg.content.back();
            // 检查ASCII标点
            if (last_char == ' ' || last_char == '\n') {
                ends_with_punctuation = true;
            }
            // 检查中文标点（UTF-8编码，占3个字节）
            if (last_msg.content.length() >= 3) {
                std::string last_three = last_msg.content.substr(last_msg.content.length() - 3);
                if (last_three == "，" || last_three == "。" || 
                    last_three == "！" || last_three == "？" ||
                    last_three == "、" || last_three == "；") {
                    ends_with_punctuation = true;
                }
            }
        }

        if (!ends_with_punctuation) {
            last_msg.content += " ";
        }

        last_msg.content += content;
        last_msg.timestamp = now_ms;  // 更新时间戳
        last_message_append_time_ = now_ms;

        ESP_LOGI(TAG, "[消息合并] 已合并: [%s] %d -> %d 字符, 新增: %s", 
                 role.c_str(), (int)old_length, (int)last_msg.content.length(),
                 content.substr(0, 30).c_str());
    } else {
        // 创建新消息
        ChatMessage msg;
        msg.session_id = current_session_id_;
        msg.role = role;
        msg.content = content;
        msg.timestamp = now_ms;
        msg.is_critical = (role == "user");  // 用户消息标记为关键

        chat_message_queue_.push_back(msg);
        current_session_msg_count_++;
        last_message_role_ = role;
        last_message_append_time_ = now_ms;

        ESP_LOGI(TAG, "[消息合并] 新消息: [%s] %s (队列: %d, 关键: %d)", 
                 role.c_str(), content.substr(0, 30).c_str(), 
                 (int)chat_message_queue_.size(), msg.is_critical ? 1 : 0);
    }

    last_message_time_ = (int64_t)time(NULL);  // 更新最后消息时间（秒）

    // 限制队列大小，防止内存溢出
    while (chat_message_queue_.size() > MAX_CACHED_MESSAGES) {
        chat_message_queue_.pop_front();
        ESP_LOGW(TAG, "聊天队列已满，丢弃旧消息");
    }
}

/**
 * @brief 记录聊天消息 - 外部调用接口
 * @param role 消息角色
 * @param content 消息内容
 */
void ChatSessionManager::RecordChatMessage(const std::string& role, const std::string& content) {
    if (stopping_ || !chat_sync_enabled_ || content.empty() ||
        (role != "user" && role != "assistant")) return;
    std::lock_guard<std::mutex> lock(incoming_mutex_);
    if (incoming_messages_.size() >= MAX_CACHED_MESSAGES) incoming_messages_.pop_front();
    incoming_messages_.emplace_back(role, content);
}

void ChatSessionManager::RecordTask(void* arg) {
    auto* manager = static_cast<ChatSessionManager*>(arg);
    while (!manager->stopping_) {
        std::pair<std::string, std::string> message;
        {
            std::lock_guard<std::mutex> lock(manager->incoming_mutex_);
            if (!manager->incoming_messages_.empty()) {
                message = std::move(manager->incoming_messages_.front());
                manager->incoming_messages_.pop_front();
            }
        }
        if (!message.second.empty()) manager->ProcessRecordedMessage(message.first, message.second);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    --manager->active_tasks_;
    vTaskDelete(nullptr);
}

void ChatSessionManager::ProcessRecordedMessage(const std::string& role, const std::string& content) {
    if (!chat_sync_enabled_ || stopping_) return;
    QueueChatMessage(role, content);

    if (role != "user" || content.empty()) {
        return;
    }

    if (session_ending_in_progress_.load()) {
        return;
    }

    auto trim_ascii = [](std::string s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r')) {
            s.pop_back();
        }
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\n' || s.front() == '\r')) {
            s.erase(s.begin());
        }
        return s;
    };

    auto to_lower_ascii = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return s;
    };

    std::string text = trim_ascii(content);
    std::string lower = to_lower_ascii(text);

    bool is_end = false;
    if (
        lower == "bye" || lower == "goodbye" || lower == "stop" || lower == "quit" || lower == "exit" ||
        text == "拜拜" || text == "再见" || text == "再見" || text == "退下" || text == "闭嘴" || text == "閉嘴" ||
        text == "结束" || text == "結束" || text == "结束会话" || text == "結束會話" ||
        text == "结束对话" || text == "結束對話" || text == "结束聊天" || text == "結束聊天" ||
        text == "结束吧" || text == "結束吧" || text == "停止"
    ) {
        is_end = true;
    }

    if (!is_end) {
        if (text.rfind("拜拜", 0) == 0 || text.rfind("再见", 0) == 0 || text.rfind("再見", 0) == 0) {
            is_end = true;
        }
    }

    if (!is_end) {
        if (
            text.find("拜拜") != std::string::npos ||
            text.find("再见") != std::string::npos ||
            text.find("再見") != std::string::npos
        ) {
            is_end = true;
        }
    }

    if (is_end) {
        ESP_LOGI(TAG, "[结束话语] 检测到用户结束话语，触发结束会话: %s", content.c_str());
        UserEndChatSession();
    }
}

/**
 * @brief 同步聊天消息到MCP服务器 - 批量上传消息
 * 
 * @param messages 待同步的消息队列
 * @param device_id 设备ID
 * @param mcp_server_base MCP服务器基础URL
 * @return true=同步成功, false=同步失败
 */
bool ChatSessionManager::SyncChatMessages(
    std::deque<ChatMessage>& messages,
    const std::string& device_id,
    const std::string& mcp_server_base,
    const std::string& auth_token
) {
    if (messages.empty()) return true;

    try {
        auto network = GetDeviceMcpWifiNetwork();
        if (!network) {
            return false;
        }

        auto http = network->CreateHttp(10);
        if (!http) return false;

        // 构造批量消息请求
        cJSON* request = cJSON_CreateObject();
        cJSON_AddStringToObject(request, "device_id", device_id.c_str());

        cJSON* msg_array = cJSON_CreateArray();
        for (const auto& msg : messages) {
            cJSON* item = cJSON_CreateObject();
            cJSON_AddStringToObject(item, "session_id", msg.session_id.c_str());
            cJSON_AddStringToObject(item, "role", msg.role.c_str());
            cJSON_AddStringToObject(item, "content", msg.content.c_str());
            cJSON_AddNumberToObject(item, "timestamp", (double)msg.timestamp);
            cJSON_AddItemToArray(msg_array, item);
        }
        cJSON_AddItemToObject(request, "messages", msg_array);

        char* json_str = cJSON_PrintUnformatted(request);
        std::string body(json_str);
        cJSON_free(json_str);
        cJSON_Delete(request);

        http->SetTimeout(5000);
        http->SetHeader("Content-Type", "application/json");
        ApplyDeviceMcpAuthorization(*http, auth_token);
        http->SetContent(std::move(body));

        std::string url = mcp_server_base + "/api/chat/batch";
        if (!http->Open("POST", url)) {
            return false;
        }

        int status_code = http->GetStatusCode();
        http->Close();

        if (status_code == 200) {
            ESP_LOGI(TAG, "同步 %d 条聊天记录成功", (int)messages.size());
            return true;
        }

        if (IsDeviceMcpAuthenticationFailure(status_code)) {
            ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
        }
        ESP_LOGW(TAG, "同步聊天记录失败，状态码: %d", status_code);
        return false;

    } catch (...) {
        ESP_LOGE(TAG, "同步聊天记录异常");
        return false;
    }
}

/**
 * @brief 聊天同步后台任务 - FreeRTOS任务函数
 * 
 * 功能说明：
 * 1. 每5秒执行一次同步检查
 * 2. 检测会话超时（60秒无消息自动结束）
 * 3. 智能消息同步（保留最后一条用于合并）
 * 4. 同步失败时消息放回队列
 * 
 * @param arg ChatSessionManager实例指针
 */
void ChatSessionManager::ChatSyncTask(void* arg) {
    ChatSessionManager* manager = static_cast<ChatSessionManager*>(arg);
    std::string device_id = Board::GetInstance().GetUuid();

    while (!manager->stopping_) {
        for (int i = 0; i < 50 && !manager->stopping_; ++i) vTaskDelay(pdMS_TO_TICKS(100));
        if (manager->stopping_) break;

        if (!manager->chat_sync_enabled_) continue;

        // 检查会话是否超时（使用动态超时时间）
        {
            std::lock_guard<std::mutex> lock(manager->chat_queue_mutex_);
            if (!manager->current_session_id_.empty() && manager->last_message_time_ > 0) {
                int64_t now = (int64_t)time(NULL);
                int64_t idle_seconds = now - manager->last_message_time_;
                int timeout_seconds = manager->GetSessionTimeout();

                if (idle_seconds > timeout_seconds) {
                    // Runs on the sync worker, never the display/audio path.
                    manager->EndCurrentSessionRemote();
                    ESP_LOGI(TAG, "会话超时结束: %s (空闲 %ld 秒, 超时阈值 %d 秒, 共 %d 条消息)", 
                             manager->current_session_id_.c_str(), 
                             (long)idle_seconds,
                             timeout_seconds,
                             manager->current_session_msg_count_);
                    manager->current_session_id_.clear();
                    manager->last_message_time_ = 0;
                    manager->current_session_msg_count_ = 0;
                    manager->last_message_role_.clear();
                    manager->last_message_append_time_ = 0;
                }
            }
        }

        if (!GetDeviceMcpWifiNetwork()) continue;

        // 取出待同步的消息（但保留最后一条消息，以便继续合并）
        std::deque<ChatMessage> to_sync;
        {
            std::lock_guard<std::mutex> lock(manager->chat_queue_mutex_);
            if (manager->chat_message_queue_.empty()) continue;

            // 检查最后一条消息是否还在合并窗口内（使用动态超时）
            int64_t now_ms = (int64_t)time(NULL) * 1000;
            bool last_msg_in_merge_window = false;

            if (!manager->chat_message_queue_.empty()) {
                int64_t time_since_last = now_ms - manager->last_message_append_time_;
                int merge_timeout = manager->GetMergeTimeout(manager->last_message_role_);
                last_msg_in_merge_window = (time_since_last < merge_timeout);
            }

            if (last_msg_in_merge_window && manager->chat_message_queue_.size() == 1) continue;
            if (last_msg_in_merge_window && manager->chat_message_queue_.size() > 1) {
                // 保留最后一条消息，同步其他消息
                size_t sync_count = manager->chat_message_queue_.size() - 1;
                for (size_t i = 0; i < sync_count; i++) {
                    to_sync.push_back(manager->chat_message_queue_.front());
                    manager->chat_message_queue_.pop_front();
                }
                ESP_LOGI(TAG, "[同步] 保留最后一条消息用于合并，同步 %d 条", (int)sync_count);
            } else {
                // 合并窗口已过，同步所有消息
                to_sync.swap(manager->chat_message_queue_);
                ESP_LOGI(TAG, "[同步] 合并窗口已过，同步所有 %d 条消息", (int)to_sync.size());
            }

            if (to_sync.empty()) continue;
        }

        // Keep retries queued until their 5/10/20-second backoff has elapsed.
        {
            std::lock_guard<std::mutex> lock(manager->chat_queue_mutex_);
            const int64_t now_ms = (int64_t)time(NULL) * 1000;
            for (auto it = to_sync.begin(); it != to_sync.end();) {
                if (it->retry_count > 0 &&
                    now_ms - it->last_retry_time < manager->GetRetryDelay(it->retry_count - 1)) {
                    manager->chat_message_queue_.push_back(std::move(*it));
                    it = to_sync.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (to_sync.empty()) continue;
        // 尝试同步
        if (!SyncChatMessages(to_sync, device_id, manager->mcp_server_base_, manager->auth_token_)) {
            // 同步失败，检查是否应该重试
            std::lock_guard<std::mutex> lock(manager->chat_queue_mutex_);
            
            std::deque<ChatMessage> retry_queue;
            for (auto& msg : to_sync) {
                if (manager->ShouldRetry(msg)) {
                    retry_queue.push_back(msg);
                } else {
                    manager->MarkMessageFailed(msg);
                }
            }
            
            // 将需要重试的消息放回队列头部
            for (auto it = retry_queue.rbegin(); it != retry_queue.rend(); ++it) {
                manager->chat_message_queue_.push_front(*it);
            }
            
            // 限制队列大小
            while (manager->chat_message_queue_.size() > MAX_CACHED_MESSAGES) {
                auto& dropped = manager->chat_message_queue_.back();
                ESP_LOGW(TAG, "[队列溢出] 丢弃消息: [%s] %s", 
                         dropped.role.c_str(), dropped.content.substr(0, 30).c_str());
                manager->chat_message_queue_.pop_back();
            }
            
            ESP_LOGW(TAG, "[同步失败] 重试队列: %d, 丢弃: %d", 
                     (int)retry_queue.size(), (int)(to_sync.size() - retry_queue.size()));
        } else {
            ESP_LOGI(TAG, "[同步成功] 已同步 %d 条消息", (int)to_sync.size());
        }
    }
    --manager->active_tasks_;
    vTaskDelete(nullptr);
}

/**
 * @brief 本地结束会话 - 清理本地会话状态（不通知服务器）
 * 用于超时自动结束或系统关闭时的清理
 */
void ChatSessionManager::EndChatSession() {
    std::lock_guard<std::mutex> lock(chat_queue_mutex_);
    if (!current_session_id_.empty()) {
        ESP_LOGI(TAG, "会话本地结束: %s (共 %d 条消息)", 
                 current_session_id_.c_str(), current_session_msg_count_);
        current_session_id_.clear();
        last_message_time_ = 0;
        current_session_msg_count_ = 0;
        last_message_role_.clear();
        last_message_append_time_ = 0;
    }
}

/**
 * @brief 用户主动结束会话 - 异步通知MCP服务器并清理本地状态
 * 
 * 功能说明：
 * 1. 立即清空本地会话状态
 * 2. 创建独立任务异步调用MCP服务（避免阻塞）
 * 3. 设置5秒保护期，防止助手告别语创建新会话
 * 4. 线程安全的状态管理
 */
void ChatSessionManager::UserEndChatSession() {
    // 设置会话结束中标志，防止新消息创建新会话
    if (stopping_ || session_ending_in_progress_.exchange(true)) return;

    std::string session_to_end;
    std::string device_to_end;
    {
        std::lock_guard<std::mutex> lock(chat_queue_mutex_);
        session_to_end = current_session_id_;
        device_to_end = Board::GetInstance().GetUuid();

        // 立即清空本地会话状态，防止新消息加入
        if (!session_to_end.empty()) {
            ESP_LOGI(TAG, "用户主动结束会话: %s (本地清理)", session_to_end.c_str());
            current_session_id_.clear();
            last_message_time_ = 0;
            current_session_msg_count_ = 0;
            last_message_role_.clear();
            last_message_append_time_ = 0;
        }
    }

    if (!session_to_end.empty()) {
        // 在独立任务中调用 MCP 服务（非阻塞）
        struct EndSessionParams {
            std::string session_id;
            std::string device_id;
            std::string mcp_server_base;
            std::string auth_token;
            ChatSessionManager* manager;
        };

        EndSessionParams* params = new EndSessionParams{
            session_to_end, 
            device_to_end,
            mcp_server_base_,
            auth_token_,
            this
        };

        auto end_session_task = [](void* arg) {
            EndSessionParams* params = static_cast<EndSessionParams*>(arg);

            ESP_LOGI(TAG, "异步结束会话: %s", params->session_id.c_str());

            // 调用 MCP 服务（可能阻塞 5 秒，但不影响主线程）
            try {
                auto network = GetDeviceMcpWifiNetwork();
                if (!network) {
                    ESP_LOGW(TAG, "网络未就绪，无法结束会话");
                    params->manager->session_ending_in_progress_ = false;
                    --params->manager->active_tasks_;
                    delete params;
                    vTaskDelete(NULL);
                    return;
                }

                auto http = network->CreateHttp(5);
                if (!http) {
                    params->manager->session_ending_in_progress_ = false;
                    --params->manager->active_tasks_;
                    delete params;
                    vTaskDelete(NULL);
                    return;
                }

                // 构造请求
                cJSON* request = cJSON_CreateObject();
                cJSON_AddStringToObject(request, "device_id", params->device_id.c_str());
                cJSON_AddStringToObject(request, "session_id", params->session_id.c_str());

                char* json_str = cJSON_PrintUnformatted(request);
                std::string body(json_str);
                cJSON_free(json_str);
                cJSON_Delete(request);

                http->SetTimeout(5000);
                http->SetHeader("Content-Type", "application/json");
                ApplyDeviceMcpAuthorization(*http, params->auth_token);
                http->SetContent(std::move(body));

                std::string url = params->mcp_server_base + "/api/chat/session/end";
                if (http->Open("POST", url)) {
                    int status_code = http->GetStatusCode();
                    std::string response = http->ReadAll();
                    http->Close();

                    if (status_code == 200) {
                        ESP_LOGI(TAG, "✓ 会话已结束: %s (总结生成中...)", params->session_id.c_str());
                    } else {
                        if (IsDeviceMcpAuthenticationFailure(status_code)) {
                            ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
                        }
                        ESP_LOGW(TAG, "结束会话失败: HTTP %d", status_code);
                    }
                } else {
                    ESP_LOGW(TAG, "无法连接到 MCP 服务");
                }
            } catch (...) {
                ESP_LOGE(TAG, "结束会话异常");
            }

            // 延迟5秒后重置标志位，确保助手的告别语不会创建新会话
            for (int i = 0; i < 50 && !params->manager->stopping_; ++i) vTaskDelay(pdMS_TO_TICKS(100));
            params->manager->session_ending_in_progress_ = false;
            ESP_LOGI(TAG, "会话结束流程完成，允许创建新会话");

            --params->manager->active_tasks_;
            delete params;
            vTaskDelete(NULL);
        };

        ++active_tasks_;
        if (xTaskCreate(end_session_task, "end_session", 6144, params, 2, NULL) != pdPASS) {
            --active_tasks_;
            session_ending_in_progress_ = false;
            delete params;
        }

        ESP_LOGI(TAG, "会话结束请求已发送（异步）");
    } else {
        // 如果没有会话，立即重置标志位
        session_ending_in_progress_ = false;
    }
}

/**
 * @brief 设置同步开关 - 启用或禁用消息同步功能
 * @param enabled true=启用同步, false=禁用同步
 */
void ChatSessionManager::SetSyncEnabled(bool enabled) {
    chat_sync_enabled_ = enabled;
}

/**
 * @brief 获取同步状态
 * @return true=同步已启用, false=同步已禁用
 */
bool ChatSessionManager::IsSyncEnabled() const {
    return chat_sync_enabled_;
}

/**
 * @brief 获取当前会话ID - 线程安全
 * @return 当前会话ID字符串（空字符串表示无活跃会话）
 */
std::string ChatSessionManager::GetCurrentSessionId() const {
    std::lock_guard<std::mutex> lock(chat_queue_mutex_);
    return current_session_id_;
}

/**
 * @brief 获取消息队列大小 - 线程安全
 * @return 队列中待同步的消息数量
 */
int ChatSessionManager::GetQueueSize() const {
    std::lock_guard<std::mutex> lock(chat_queue_mutex_);
    return (int)chat_message_queue_.size();
}

/**
 * @brief 获取当前会话消息总数 - 线程安全
 * @return 当前会话已记录的消息数量
 */
int ChatSessionManager::GetCurrentSessionMessageCount() const {
    std::lock_guard<std::mutex> lock(chat_queue_mutex_);
    return current_session_msg_count_;
}

/**
 * @brief 检查会话是否正在结束
 * @return true=会话正在结束过程中, false=正常状态
 */
bool ChatSessionManager::IsSessionEndingInProgress() const {
    return session_ending_in_progress_.load();
}


/**
 * @brief 强制开始新会话 - 结束旧会话并创建新会话
 * 
 * 用于唤醒词触发时，确保每次唤醒都使用新的会话ID
 * 
 * @param reason 结束旧会话的原因（默认为"wake_word"）
 * @return 新会话ID
 */
std::string ChatSessionManager::ForceStartNewSession(const std::string& reason) {
    std::unique_lock<std::mutex> lock(chat_queue_mutex_);
    
    // 如果有旧会话，先结束它
    if (!current_session_id_.empty()) {
        ESP_LOGI(TAG, "强制结束旧会话: %s (原因: %s, 消息数: %d)", 
                 current_session_id_.c_str(), reason.c_str(), current_session_msg_count_);
        
        // 清空本地状态
        current_session_id_.clear();
        last_message_time_ = 0;
        current_session_msg_count_ = 0;
        last_message_role_.clear();
        last_message_append_time_ = 0;
    }
    
    // 创建新会话（在锁外调用，避免死锁）
    std::string new_session_id;
    {
        // 临时释放锁
        lock.unlock();
        new_session_id = StartNewSession();
        lock.lock();
    }
    
    current_session_id_ = new_session_id;
    ESP_LOGI(TAG, "✓ 新会话已创建: %s (触发原因: %s)", new_session_id.c_str(), reason.c_str());
    
    return new_session_id;
}

/**
 * @brief 判断是否应该重试
 * 
 * 使用指数退避策略：5秒、10秒、20秒
 * 
 * @param msg 消息对象
 * @return true=应该重试, false=不应该重试
 */
bool ChatSessionManager::ShouldRetry(ChatMessage& msg) {
    if (msg.retry_count >= MAX_RETRY_COUNT) return false;
    msg.last_retry_time = (int64_t)time(NULL) * 1000;
    ++msg.retry_count;
    return true;
}

/**
 * @brief 获取重试延迟时间（指数退避）
 * 
 * @param retry_count 当前重试次数
 * @return 延迟时间（毫秒）
 */
int ChatSessionManager::GetRetryDelay(int retry_count) {
    // 指数退避: 5秒, 10秒, 20秒
    return RETRY_BASE_DELAY_MS * (1 << retry_count);
}

/**
 * @brief 标记消息失败
 * 
 * @param msg 消息对象
 */
void ChatSessionManager::MarkMessageFailed(ChatMessage& msg) {
    if (msg.is_critical) {
        ESP_LOGE(TAG, "[消息失败] 关键消息同步失败: [%s] %s", 
                 msg.role.c_str(), msg.content.substr(0, 50).c_str());
    } else {
        ESP_LOGW(TAG, "[消息失败] 消息同步失败: [%s] %s", 
                 msg.role.c_str(), msg.content.substr(0, 50).c_str());
    }
}

/**
 * @brief 检查是否为完整句子
 * 
 * @param content 消息内容
 * @return true=完整句子, false=不完整
 */
bool ChatSessionManager::IsCompleteSentence(const std::string& content) {
    if (content.empty()) return false;
    
    // 检查中文标点（UTF-8编码，占3个字节）
    if (content.length() >= 3) {
        std::string last_three = content.substr(content.length() - 3);
        if (last_three == "。" || last_three == "！" || 
            last_three == "？" || last_three == "…" ||
            last_three == "，" || last_three == "；") {
            return true;
        }
    }
    
    // 检查英文标点
    char last_char = content.back();
    return (last_char == '.' || last_char == '!' || last_char == '?' || 
            last_char == ',' || last_char == ';');
}

/**
 * @brief 获取动态合并超时时间
 * 
 * @param role 消息角色
 * @return 超时时间（毫秒）
 */
int ChatSessionManager::GetMergeTimeout(const std::string& role) {
    if (role == "assistant") {
        return ASSISTANT_MERGE_TIMEOUT_MS;  // AI回复通常更快，3秒窗口
    } else {
        return USER_MERGE_TIMEOUT_MS;  // 用户说话可能有停顿，8秒窗口
    }
}

/**
 * @brief 获取动态会话超时时间
 * 
 * 根据消息数量动态调整超时时间
 * 
 * @return 超时时间（秒）
 */
int ChatSessionManager::GetSessionTimeout() {
    int msg_count = current_session_msg_count_;
    
    if (msg_count < 3) {
        return 180;  // 对话刚开始，给更多时间（3分钟）
    } else if (msg_count < 10) {
        return 120;   // 对话进行中（2分钟）
    } else {
        return 90;   // 对话较长，正常超时（1.5分钟）
    }
}
