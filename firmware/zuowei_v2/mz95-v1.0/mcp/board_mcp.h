#pragma once

#include <string>
#include <mutex>
#include <atomic>
#include <memory>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

class ChatSessionManager;
struct cJSON;

class BoardMcp {
public:
    /**
     * @brief 构造板级 MCP 管理器
     * @param chat_session_manager 聊天会话管理器实例，用于注册聊天相关工具。
     * @param server_base 远程 MCP/FastAPI 服务基础地址。
     * @param auth_token 远程 Device MCP 服务固定 Bearer Token。
     */
    BoardMcp(
        ChatSessionManager* chat_session_manager,
        const std::string& server_base,
        const std::string& auth_token
    );

    /**
     * @brief 析构函数
     *
     * 析构时会停止心跳任务，释放与 MCP 相关的后台资源。
     */
    ~BoardMcp();

    /**
     * @brief 启动 MCP 相关后台任务
     *
     * 会分别启动：
     * 1. 工具延迟初始化任务
     * 2. 设备连接与注册任务
     */
    void Start();

    bool IsConnected() const { return mcp_connected_; }
    void SetConnected(bool connected) { mcp_connected_ = connected; }
    
    std::string GetServerBase() const { return server_base_; }

    static std::string GetMacAddress();
    bool SendDeviceStatus(const std::string& status);
    std::string CallRemoteMcp(const std::string& tool_name, cJSON* arguments, bool throw_on_error = false);
    bool CheckMcpServiceReachability();
    bool ConnectAndRegisterDevice();

private:
    struct CallbackState {
        std::mutex mutex;
        bool alive = true;
    };
    std::shared_ptr<CallbackState> callback_state_ = std::make_shared<CallbackState>();
    std::atomic<bool> stopping_{false};
    std::atomic<int> active_tasks_{0};
    std::atomic<bool> tools_ready_{false};
    ChatSessionManager* chat_session_manager_ = nullptr; ///< 聊天会话管理器，用于聊天会话类 MCP 工具。
    std::string server_base_;                            ///< 远程 MCP 服务基础地址。
    std::string auth_token_;                             ///< 固定 Bearer Token；只用于请求头，不得写入日志。
    std::atomic<bool> mcp_connected_{false};                         ///< 当前设备与远程 MCP 服务的连接状态标记。
    std::mutex kb_description_mutex_;                    ///< 保护 KB description 获取与缓存状态的互斥锁。
    bool kb_description_fetched_this_boot_ = false;      ///< 本次开机是否已成功执行过“联网后拉取 description”流程。
    std::string cached_kb_description_;                  ///< 本次开机缓存的 KB description，避免重复远程拉取。
    bool kb_description_fetch_attempted_ = false;        ///< 本次开机是否尝试过拉取/替换 KB description。
    bool kb_description_remote_success_ = false;         ///< 最近一次拉取是否成功拿到远程 description。
    bool kb_description_applied_ = false;                ///< 最近一次是否成功更新到 `self.kb.search` 工具。
    int kb_description_last_http_status_ = -1;           ///< 最近一次拉取 `/api/tool/description` 的 HTTP 状态码。
    std::string kb_description_source_ = "default";      ///< 当前使用的 KB description 来源：default / remote。
    std::string kb_description_last_request_url_;        ///< 最近一次拉取 description 的请求 URL。
    std::string kb_description_last_error_;              ///< 最近一次拉取/替换失败原因，便于诊断。

    static void DelayedMcpInitTask(void* arg);
    static void McpConnectTask(void* arg);
    
    /**
     * @brief 获取本地默认的知识库工具 description
     * @return 默认 description 文本。
     */
    std::string GetDefaultKbDescription() const;

    /**
     * @brief 从远程服务拉取知识库工具 description
     *
     * 该方法要求设备已经具备可用网络；若拉取失败则回退为默认 description。
     *
     * @param default_kb_description 本地默认 description，用于失败兜底。
     * @return 远程拉取成功时返回远程 description，否则返回默认 description。
     */
    std::string FetchRemoteKbDescription(const std::string& default_kb_description);

    /**
     * @brief 在设备首次成功联网注册后，拉取并缓存远程 KB description
     *
     * 该方法在每次开机周期内只应执行一次：
     * 1. 若本次开机已拉取过，则直接跳过
     * 2. 若尚未拉取，则请求远程 description
     * 3. 拉取成功或失败后都写入本地缓存
     * 4. 将最终 description 更新到已注册的 `self.kb.search` 工具上
     */
    void EnsureKbDescriptionFetchedAfterConnect();

    /**
     * @brief 注册板级自定义 MCP 工具
     *
     * 初始化阶段先用默认 description 注册 `self.kb.search`，
     * 待联网成功后再动态更新为远程下发的 description。
     */
    void InitializeTools();
};
