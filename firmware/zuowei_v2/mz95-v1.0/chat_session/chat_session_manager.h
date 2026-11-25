/**
 * @file chat_session_manager.h
 * @brief 聊天会话管理器 - 从 bread-compact-wifi-lcd 移植
 * 
 * 主要功能：
 * - 会话生命周期管理（创建、结束、超时）
 * - 消息队列管理和智能合并
 * - 定期同步消息到MCP服务器
 * - 线程安全的并发访问控制
 */

#ifndef CHAT_SESSION_MANAGER_H
#define CHAT_SESSION_MANAGER_H

#include <string>
#include <deque>
#include <mutex>
#include <atomic>
#include <utility>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

/**
 * @brief 单条聊天消息的数据结构
 *
 * 该结构用于本地缓存待同步到 MCP 服务的消息，
 * 既包含消息内容，也包含同步重试所需的状态信息。
 */
struct ChatMessage {
    std::string session_id;      ///< 消息所属会话 ID，用于将多条消息归属到同一会话。
    std::string role;            ///< 消息角色，通常为 "user" 或 "assistant"。
    std::string content;         ///< 消息正文内容。
    int64_t timestamp;           ///< 消息时间戳，单位毫秒，用于排序和服务端还原时间线。
    int retry_count = 0;         ///< 当前消息已重试次数，用于控制最大重试上限。
    int64_t last_retry_time = 0; ///< 上次重试时间戳，单位毫秒，用于指数退避判断。
    bool is_critical = false;    ///< 是否关键消息，关键消息失败时会输出更高优先级日志。
};

class ChatSessionManager {
public:
    static constexpr int CHAT_SYNC_INTERVAL_MS = 5000;       ///< 后台同步任务执行周期，单位毫秒。
    static constexpr int MAX_CACHED_MESSAGES = 50;           ///< 本地缓存消息上限，超过后丢弃最旧消息。
    static constexpr int SESSION_IDLE_TIMEOUT_SEC = 60;      ///< 历史默认会话空闲超时，当前主要由动态超时逻辑替代。
    static constexpr int MESSAGE_MERGE_TIMEOUT_MS = 5000;    ///< 历史默认消息合并窗口，当前主要由角色动态窗口替代。
    static constexpr int MAX_RETRY_COUNT = 3;                ///< 单条消息最大重试次数。
    static constexpr int RETRY_BASE_DELAY_MS = 5000;         ///< 重试基准延迟，指数退避从该值开始计算。
    static constexpr int USER_MERGE_TIMEOUT_MS = 8000;       ///< 用户消息合并窗口，用户说话停顿较长，窗口更大。
    static constexpr int ASSISTANT_MERGE_TIMEOUT_MS = 3000;  ///< 助手消息合并窗口，AI 输出更连续，窗口更短。

    /**
     * @brief 构造聊天会话管理器
     * @param mcp_server_base MCP 服务基础地址，例如 `http://x.x.x.x:port`
     * @param auth_token Device MCP 固定 Bearer Token。
     */
    ChatSessionManager(const std::string& mcp_server_base, const std::string& auth_token);

    /**
     * @brief 析构函数
     *
     * 析构时会停止后台任务，并清理当前会话状态。
     */
    ~ChatSessionManager();

    /**
     * @brief 初始化管理器
     *
     * 启动后台同步任务，开始处理消息同步和会话超时检查。
     */
    void Initialize();

    /**
     * @brief 关闭管理器
     *
     * 停止后台任务，并结束本地会话状态。
     */
    void Shutdown();

    /**
     * @brief 开始一个新会话
     * @return 新会话 ID；若远程创建失败，则返回本地生成的会话 ID。
     */
    std::string StartNewSession();

    /**
     * @brief 强制开始一个新会话
     *
     * 如果当前已有旧会话，会先将本地旧会话清理掉，再创建新会话。
     *
     * @param reason 触发强制新会话的原因，主要用于日志记录，例如 `wake_word`。
     * @return 新创建的会话 ID。
     */
    std::string ForceStartNewSession(const std::string& reason = "wake_word");

    /**
     * @brief 远程结束当前会话
     * @return true 表示远程结束成功，false 表示失败或当前无活跃会话。
     */
    bool EndCurrentSessionRemote();

    /**
     * @brief 本地结束当前会话
     *
     * 仅清理本地状态，不主动通知 MCP 服务。
     */
    void EndChatSession();

    /**
     * @brief 用户主动结束当前会话
     *
     * 该方法会立即清理本地状态，并异步通知 MCP 服务结束会话。
     */
    void UserEndChatSession();

    /**
     * @brief 将一条消息加入本地缓存队列
     *
     * 内部会根据角色和时间窗口决定是新建消息还是合并到上一条消息。
     *
     * @param role 消息角色，通常为 `user` 或 `assistant`。
     * @param content 消息内容，空内容会被忽略。
     */
    void QueueChatMessage(const std::string& role, const std::string& content);

    /**
     * @brief 记录一条聊天消息
     *
     * 这是给外部模块调用的主入口。除了入队外，还会检测用户是否说了
     * “再见”“结束对话”等结束话语，并在命中时主动结束会话。
     *
     * @param role 消息角色，通常为 `user` 或 `assistant`。
     * @param content 消息内容。
     */
    void RecordChatMessage(const std::string& role, const std::string& content);

    /**
     * @brief 设置聊天同步开关
     * @param enabled true 表示启用消息同步，false 表示暂停同步。
     */
    void SetSyncEnabled(bool enabled);

    /**
     * @brief 查询当前是否启用聊天同步
     * @return true 表示已启用，false 表示已禁用。
     */
    bool IsSyncEnabled() const;

    /**
     * @brief 获取当前活跃会话 ID
     * @return 当前会话 ID；若无活跃会话则返回空字符串。
     */
    std::string GetCurrentSessionId() const;

    /**
     * @brief 获取本地待同步消息数量
     * @return 当前消息队列长度。
     */
    int GetQueueSize() const;

    /**
     * @brief 获取当前会话累计消息条数
     * @return 当前会话已记录的消息条数。
     */
    int GetCurrentSessionMessageCount() const;

    /**
     * @brief 查询会话是否处于“正在结束”的保护期
     * @return true 表示会话结束流程仍在进行中，false 表示正常状态。
     */
    bool IsSessionEndingInProgress() const;

    /**
     * @brief 生成本地会话 ID
     * @return 基于时间戳生成的本地会话 ID。
     */
    static std::string GenerateSessionId();

    /**
     * @brief 批量同步聊天消息到 MCP 服务
     * @param messages 待同步的消息队列，会按当前内容批量上传。
     * @param device_id 当前设备 ID，用于服务端归属设备。
     * @param mcp_server_base MCP 服务基础地址，用于拼接上传接口 URL。
     * @return true 表示同步成功，false 表示同步失败。
     */
    static bool SyncChatMessages(
        std::deque<ChatMessage>& messages,
        const std::string& device_id,
        const std::string& mcp_server_base,
        const std::string& auth_token
    );

private:
    std::atomic<bool> stopping_{false};
    std::atomic<int> active_tasks_{0};
    std::mutex incoming_mutex_;
    std::deque<std::pair<std::string, std::string>> incoming_messages_;
    static void RecordTask(void* arg);
    void ProcessRecordedMessage(const std::string& role, const std::string& content);
    std::string mcp_server_base_;                     ///< MCP 服务基础地址，用于所有会话/消息同步接口。
    std::string auth_token_;                          ///< 固定 Bearer Token；只用于请求头，不得写入日志。
    TaskHandle_t chat_sync_task_handle_ = nullptr;    ///< 后台同步任务句柄，非空表示任务已启动。
    std::string current_session_id_;                  ///< 当前活跃会话 ID；空字符串表示当前没有活跃会话。
    std::atomic<bool> chat_sync_enabled_{true};
    int64_t last_message_time_ = 0;                   ///< 最近一条消息的时间，单位秒，用于会话空闲超时判断。
    int current_session_msg_count_ = 0;               ///< 当前会话累计消息数，用于动态会话超时判断。
    std::string last_message_role_;                   ///< 最近一次追加/合并的消息角色，用于合并决策。
    int64_t last_message_append_time_ = 0;            ///< 最近一次消息追加时间，单位毫秒，用于消息合并窗口判断。
    std::deque<ChatMessage> chat_message_queue_;      ///< 本地待同步消息队列。
    mutable std::mutex chat_queue_mutex_;             ///< 保护会话状态和消息队列的互斥锁。
    std::atomic<bool> ending_session_{false};         ///< 预留结束状态标志，当前基本未使用。
    std::atomic<bool> session_ending_in_progress_{false}; ///< 会话结束保护标志，防止结束期间新消息误建新会话。

    /**
     * @brief 启动后台同步任务
     */
    void StartSyncTask();

    /**
     * @brief 停止后台同步任务
     */
    void StopSyncTask();

    /**
     * @brief 判断一条消息是否需要重试
     * @param msg 待判断的消息对象，会在函数内部更新重试状态。
     * @return true 表示应进入下一次重试，false 表示应放弃该消息。
     */
    bool ShouldRetry(ChatMessage& msg);

    /**
     * @brief 根据重试次数计算退避延迟
     * @param retry_count 当前已重试次数。
     * @return 本次重试前应等待的毫秒数。
     */
    int GetRetryDelay(int retry_count);

    /**
     * @brief 标记消息最终失败
     * @param msg 已放弃重试的消息对象。
     */
    void MarkMessageFailed(ChatMessage& msg);

    /**
     * @brief 判断文本是否为完整句子
     * @param content 待判断的文本内容。
     * @return true 表示以句号、问号等结束，false 表示更可能是未说完的片段。
     */
    bool IsCompleteSentence(const std::string& content);

    /**
     * @brief 获取某个角色对应的消息合并窗口
     * @param role 消息角色，通常为 `user` 或 `assistant`。
     * @return 合并窗口时长，单位毫秒。
     */
    int GetMergeTimeout(const std::string& role);

    /**
     * @brief 获取当前会话的动态空闲超时
     * @return 超时时间，单位秒；会根据当前会话消息条数动态调整。
     */
    int GetSessionTimeout();

    /**
     * @brief 后台聊天同步任务入口
     * @param arg `ChatSessionManager*` 实例指针。
     */
    static void ChatSyncTask(void* arg);
};

#endif // CHAT_SESSION_MANAGER_H
