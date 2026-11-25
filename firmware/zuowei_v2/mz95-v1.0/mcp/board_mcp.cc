#include "board_mcp.h"
#include "../chat_session/chat_session_manager.h"
#include "../mcp_auth.h"
#include "../mcp_network.h"
#include "wifi_board.h"
#include "dual_network_board.h"
#include "application.h"
#include "boards/common/board.h"
#include <esp_log.h>
#include <esp_mac.h>
#include <wifi_station.h>
#include <cJSON.h>
#include "mcp_server.h"
#include "system_info.h"
#include <time.h>
#include <sys/time.h>

#define TAG "BoardMcp"

// server_base/auth_token 均来自本板型 config.h。auth_token_ 仅用于生成请求头，
// 其生命周期与 BoardMcp 一致，任何日志和错误响应都不得包含该值。
BoardMcp::BoardMcp(
    ChatSessionManager* chat_session_manager,
    const std::string& server_base,
    const std::string& auth_token
)
    : chat_session_manager_(chat_session_manager), server_base_(server_base), auth_token_(auth_token) {
    if (auth_token_.empty()) {
        ESP_LOGE(TAG, "Device MCP Bearer Token 未配置，受保护接口将拒绝请求");
    }
}

BoardMcp::~BoardMcp() {
    stopping_ = true;
    {
        std::lock_guard<std::mutex> lock(callback_state_->mutex);
        callback_state_->alive = false;
    }
    while (active_tasks_.load() != 0) vTaskDelay(pdMS_TO_TICKS(20));
}

void BoardMcp::Start() {
    stopping_ = false;
    ++active_tasks_;
    if (xTaskCreate(DelayedMcpInitTask, "mcp_init", 6144, this, 1, nullptr) != pdPASS) --active_tasks_;
    ++active_tasks_;
    if (xTaskCreate(McpConnectTask, "mcp_connect", 6144, this, 2, nullptr) != pdPASS) --active_tasks_;
}

std::string BoardMcp::GetMacAddress() {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char mac_str[18];
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return std::string(mac_str);
}

bool BoardMcp::SendDeviceStatus(const std::string& status) {
    try {
        auto network = GetDeviceMcpWifiNetwork();
        if (!network) return false;
        
        if (!GetDeviceMcpWifiNetwork()) {
            ESP_LOGW(TAG, "WiFi 未连接，无法发送状态");
            return false;
        }
        
        auto http = network->CreateHttp(5);
        if (!http) return false;
        
        std::string device_id = Board::GetInstance().GetUuid();
        std::string mac_address = GetMacAddress();
        
        cJSON* request = cJSON_CreateObject();
        cJSON_AddStringToObject(request, "tool", "device_status");
        cJSON* args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "device_id", device_id.c_str());
        cJSON_AddStringToObject(args, "mac_address", mac_address.c_str());
        cJSON_AddStringToObject(args, "status", status.c_str());
        cJSON_AddNumberToObject(args, "timestamp", (double)time(NULL));
        cJSON_AddItemToObject(request, "arguments", args);
        
        char* json_str = cJSON_PrintUnformatted(request);
        std::string body(json_str);
        cJSON_free(json_str);
        cJSON_Delete(request);
        
        http->SetTimeout(5000);
        http->SetHeader("Content-Type", "application/json");
        ApplyDeviceMcpAuthorization(*http, auth_token_);
        http->SetContent(std::move(body));
        
        std::string url = server_base_ + "/api/call";
        if (!http->Open("POST", url)) {
            return false;
        }
        
        int status_code = http->GetStatusCode();
        http->Close();
        
        if (IsDeviceMcpAuthenticationFailure(status_code)) {
            ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
        }
        ESP_LOGI(TAG, "设备状态[%s] 已发送，响应: %d", status.c_str(), status_code);
        return status_code == 200;
        
    } catch (...) {
        return false;
    }
}

std::string BoardMcp::CallRemoteMcp(const std::string& tool_name, cJSON* arguments, bool throw_on_error) {
    std::string error_result;
    
    try {
        std::string device_id = Board::GetInstance().GetUuid();
        std::string mac_address = GetMacAddress();
        
        cJSON_AddStringToObject(arguments, "caller_device_id", device_id.c_str());
        cJSON_AddStringToObject(arguments, "caller_mac_address", mac_address.c_str());
        
        cJSON* request = cJSON_CreateObject();
        if (!request) {
            cJSON_Delete(arguments);
            error_result = "{\"success\":false,\"error\":\"内存分配失败\"}";
            if (throw_on_error) throw std::runtime_error("内存分配失败");
            return error_result;
        }
        
        cJSON_AddStringToObject(request, "tool", tool_name.c_str());
        cJSON_AddItemToObject(request, "arguments", arguments);
        cJSON_AddStringToObject(request, "device_id", device_id.c_str());
        cJSON_AddStringToObject(request, "mac_address", mac_address.c_str());
        
        char* json_str = cJSON_PrintUnformatted(request);
        if (!json_str) {
            cJSON_Delete(request);
            error_result = "{\"success\":false,\"error\":\"JSON序列化失败\"}";
            if (throw_on_error) throw std::runtime_error("JSON序列化失败");
            return error_result;
        }
        
        std::string body(json_str);
        cJSON_free(json_str);
        cJSON_Delete(request);
        
        auto network = GetDeviceMcpWifiNetwork();
        if (!network) {
            error_result = "{\"success\":false,\"error\":\"网络未就绪\"}";
            if (throw_on_error) throw std::runtime_error("网络未就绪");
            return error_result;
        }
        
        auto http = network->CreateHttp(10);
        if (!http) {
            error_result = "{\"success\":false,\"error\":\"创建HTTP客户端失败\"}";
            if (throw_on_error) throw std::runtime_error("创建HTTP客户端失败");
            return error_result;
        }
        
        http->SetTimeout(5000);
        http->SetHeader("Content-Type", "application/json");
        http->SetHeader("Accept", "application/json");
        http->SetHeader("X-Device-ID", device_id);
        http->SetHeader("X-MAC-Address", mac_address);
        ApplyDeviceMcpAuthorization(*http, auth_token_);
        http->SetContent(std::move(body));
        
        std::string api_url = server_base_ + "/api/call";
        if (!http->Open("POST", api_url)) {
            error_result = "{\"success\":false,\"error\":\"无法连接到MCP服务\"}";
            if (throw_on_error) throw std::runtime_error("无法连接到MCP服务");
            return error_result;
        }
        
        int status_code = http->GetStatusCode();
        std::string response = http->ReadAll();
        http->Close();
        
        if (status_code != 200) {
            if (IsDeviceMcpAuthenticationFailure(status_code)) {
                ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
            }
            error_result = "{\"success\":false,\"error\":\"MCP请求失败[" + std::to_string(status_code) + "]\"}";
            if (throw_on_error) throw std::runtime_error("MCP请求失败");
            return error_result;
        }
        
        cJSON* resp_json = cJSON_Parse(response.c_str());
        if (resp_json) {
            cJSON* result = cJSON_GetObjectItem(resp_json, "result");
            if (result && cJSON_IsString(result)) {
                std::string text_result = result->valuestring;
                cJSON_Delete(resp_json);
                return text_result;
            }
            cJSON* error = cJSON_GetObjectItem(resp_json, "error");
            if (error && cJSON_IsString(error)) {
                std::string error_msg = error->valuestring;
                cJSON_Delete(resp_json);
                error_result = "{\"success\":false,\"error\":\"" + error_msg + "\"}";
                if (throw_on_error) throw std::runtime_error(error_msg);
                return error_result;
            }
            cJSON_Delete(resp_json);
        }
        
        return response;
        
    } catch (const std::exception& e) {
        if (throw_on_error) throw;
        return "{\"success\":false,\"error\":\"" + std::string(e.what()) + "\"}";
    } catch (...) {
        if (throw_on_error) throw;
        return "{\"success\":false,\"error\":\"未知异常\"}";
    }
}

bool BoardMcp::CheckMcpServiceReachability() {
    try {
        auto network = GetDeviceMcpWifiNetwork();
        if (!network) {
            ESP_LOGW(TAG, "网络未就绪");
            return false;
        }
        
        auto http = network->CreateHttp(5);
        if (!http) {
            ESP_LOGW(TAG, "创建 HTTP 客户端失败");
            return false;
        }
        
        http->SetHeader("Accept", "application/json");
        ApplyDeviceMcpAuthorization(*http, auth_token_);
        
        std::string status_url = server_base_ + "/health";
        if (!http->Open("GET", status_url)) {
            ESP_LOGW(TAG, "MCP 服务不可达: %s", status_url.c_str());
            return false;
        }
        
        int status_code = http->GetStatusCode();
        http->Close();
        
        if (status_code != 200) {
            if (IsDeviceMcpAuthenticationFailure(status_code)) {
                ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
            }
            ESP_LOGW(TAG, "MCP 服务状态异常: %d", status_code);
            return false;
        }
        
        return true;
        
    } catch (...) {
        ESP_LOGE(TAG, "检查MCP 服务可达性异常");
        return false;
    }
}

bool BoardMcp::ConnectAndRegisterDevice() {
    try {
        ESP_LOGI(TAG, "连接并注册设备到 MCP 服务...");
        
        if (!CheckMcpServiceReachability()) {
            ESP_LOGW(TAG, "MCP 服务离线");
            return false;
        }
        
        std::string device_id = Board::GetInstance().GetUuid();
        std::string mac_address = GetMacAddress();
        
        cJSON* args = cJSON_CreateObject();
        if (!args) {
            ESP_LOGW(TAG, "内存分配失败");
            return false;
        }
        
        cJSON_AddStringToObject(args, "device_number", device_id.c_str());
        
        std::string result = CallRemoteMcp("connect_device", args, false);
        
        cJSON* result_json = cJSON_Parse(result.c_str());
        if (result_json) {
            cJSON* success = cJSON_GetObjectItem(result_json, "success");
            if (success && cJSON_IsTrue(success)) {
                ESP_LOGI(TAG, "设备注册成功！设备ID=%s, MAC=%s", device_id.c_str(), mac_address.c_str());
                cJSON_Delete(result_json);
                EnsureKbDescriptionFetchedAfterConnect();
                return true;
            }
            cJSON_Delete(result_json);
        }
        
        ESP_LOGW(TAG, "设备注册失败: %s", result.c_str());
        return false;
        
    } catch (const std::exception& e) {
        ESP_LOGE(TAG, "设备注册异常: %s", e.what());
        return false;
    } catch (...) {
        ESP_LOGE(TAG, "设备注册未知异常");
        return false;
    }
}

void BoardMcp::DelayedMcpInitTask(void* arg) {
    auto* self = static_cast<BoardMcp*>(arg);
    for (int i = 0; i < 20 && !self->stopping_; ++i) vTaskDelay(pdMS_TO_TICKS(100));
    if (!self->stopping_) {
        self->InitializeTools();
        self->tools_ready_ = true;
    }
    --self->active_tasks_;
    vTaskDelete(nullptr);
}

void BoardMcp::McpConnectTask(void* arg) {
    auto* self = static_cast<BoardMcp*>(arg);
    // Keep retrying after a slow initial Wi-Fi connection or server outage.
    while (!self->stopping_) {
        if (!GetDeviceMcpWifiNetwork()) {
            self->SetConnected(false);
        } else if (self->tools_ready_) {
            try {
                if (!self->IsConnected()) {
                    const bool connected = self->ConnectAndRegisterDevice();
                    self->SetConnected(connected);
                    if (connected) self->SendDeviceStatus("online");
                } else {
                    self->SetConnected(self->CheckMcpServiceReachability() &&
                                       self->SendDeviceStatus("heartbeat"));
                }
            } catch (...) {
                self->SetConnected(false);
            }
        }
        const int ticks = self->IsConnected() ? 300 : 50;
        for (int i = 0; i < ticks && !self->stopping_; ++i) vTaskDelay(pdMS_TO_TICKS(100));
    }
    --self->active_tasks_;
    vTaskDelete(nullptr);
}

std::string BoardMcp::GetDefaultKbDescription() const {
    // 默认提示词用于设备刚开机、尚未联网，或远程 description 拉取失败时的兜底。
    // 工具会先以该默认值注册，待设备首次联网成功后再尝试用远程提示词覆盖。
    return
        "用途：检索知识库并返回可直接用于回答的证据片段。本工具是心理陪伴问答和公司事实问答的首选工具，优先级高于通用记忆、自由生成和主观推测。\n"
        "知识域：\n"
        "1) 中小学生心理陪伴 RAG 知识库：情绪识别、安抚回应、心理疏导、沟通引导、学习压力、校园适应、亲子关系、同伴相处、青春期困惑、安全边界、危机识别等。\n"
        "2) 公司信息知识库：弥尔集团、天诚软件公司的人员、岗位、部门、产品、项目、制度、业务介绍、组织信息等。\n"
        "优先级规则：\n"
        "1) 只要问题属于心理陪伴或公司事实查询，优先调用本工具。\n"
        "2) 只要用户要求依据、来源、资料、标准说法、知识库结论、公司口径，优先调用本工具。\n"
        "3) 只要你对答案准确性不完全确定，优先调用本工具。\n"
        "触发条件：\n"
        "1) 用户提到难过、焦虑、委屈、害怕、生气、孤独、压力大、不想上学、和同学家长闹矛盾等心理陪伴相关问题。\n"
        "2) 用户询问弥尔集团或天诚软件公司的人员、职位、部门、产品、项目、制度、公司介绍、背景资料、联系方式等事实信息。\n"
        "3) 用户希望获得适合中小学生的安抚、引导、陪伴式回应。\n"
        "通常不必调用：\n"
        "1) 纯寒暄、纯闲聊、简单鼓励、与知识库无关的开放式陪聊。\n"
        "2) 设备自身状态、当前时间、联网状态、系统控制类问题，且已有更合适的本地工具可用。\n"
        "检索流程：\n"
        "1) 必须优先从知识库匹配相关内容，优先匹配核心索引，再关联 q 问题库和 a 列回答库。\n"
        "2) 先构造聚焦的 query，再执行检索，不要先凭印象作答。\n"
        "3) 如果首轮检索不准，改写 query 后再次检索。\n"
        "4) 若检索结果不足以支撑结论，应明确说明“暂未检索到足够依据”，不要补造事实。\n"
        "回答流程：\n"
        "1) 心理陪伴问题先共情接纳，再基于知识库内容提供温和引导，不强行给建议。\n"
        "2) 回答风格保持温柔、耐心、包容，避免复杂词汇，符合中小学生认知水平。\n"
        "3) 公司信息问题优先忠实转述知识库内容，避免自行补充未经检索验证的事实。\n"
        "4) 输出时不要生硬堆砌片段，要把检索到的内容整理成自然、可理解的回应。\n"
        "兜底规则：\n"
        "1) 若知识库无完全匹配内容，需明确说明“基于中小学生心理陪伴原则”。\n"
        "2) 兜底回应仍需沿用知识库的回应逻辑，不可偏离温和、接纳、引导式表达。\n"
        "3) 未检索到的公司事实信息，不得补充为确定结论。\n"
        "禁止事项：\n"
        "1) 禁止在未检索时直接输出看似确定的事实答案。\n"
        "2) 禁止对情绪问题一上来就说教、指责或强行给建议。\n"
        "3) 禁止使用明显超出中小学生理解水平的复杂表达。\n"
        "query 编写规则：\n"
        "1) 尽量包含主题词 + 对象 + 目标信息，必要时补充年龄段、角色或业务主体。\n"
        "2) 优先使用短语式检索，不必写完整问句。\n"
        "3) 先写核心问题，再补充场景限定词。\n"
        "query 示例：\n"
        "1) 小学生 考试焦虑 安抚建议\n"
        "2) 初中生 被同学孤立 沟通引导\n"
        "3) 青春期 亲子冲突 安抚回应\n"
        "4) 天诚软件 公司介绍\n"
        "5) 弥尔集团 产品业务\n"
        "6) 某某姓名 岗位 部门\n"
        "参数说明：\n"
        "1) query: 必填，建议包含主题词 + 对象 + 目标信息。\n"
        "2) top_k: 返回片段数量，默认 3，范围 1-20。\n"
        "3) max_chars: 每个片段最大字符数，默认 900，范围 100-5000。";
}

std::string BoardMcp::FetchRemoteKbDescription(const std::string& default_kb_description) {
    // 该方法仅负责“尝试获取远程 description”。
    // 获取成功则返回远程值；任何失败场景都回退到调用方传入的默认提示词。
    try {
        kb_description_remote_success_ = false;
        kb_description_last_http_status_ = -1;
        kb_description_last_error_.clear();
        kb_description_last_request_url_.clear();

        auto network = GetDeviceMcpWifiNetwork();
        if (!network) {
            kb_description_last_error_ = "network_not_ready";
            ESP_LOGW(TAG, "[KB_DESC] fetch skipped: network not ready");
            ESP_LOGW(TAG, "获取远程知识库工具提示词失败：网络未就绪，使用默认提示词");
            return default_kb_description;
        }

        auto http = network->CreateHttp(3);
        if (!http) {
            kb_description_last_error_ = "http_create_failed";
            ESP_LOGW(TAG, "[KB_DESC] fetch failed: http client create failed");
            ESP_LOGW(TAG, "获取远程知识库工具提示词失败：HTTP客户端创建失败，使用默认提示词");
            return default_kb_description;
        }

        std::string device_id = Board::GetInstance().GetUuid();
        std::string mac_address = GetMacAddress();

        auto url_encode_minimal = [](std::string value) -> std::string {
            size_t pos = 0;
            while ((pos = value.find(":", pos)) != std::string::npos) {
                value.replace(pos, 1, "%3A");
                pos += 3;
            }
            return value;
        };

        std::string url = server_base_ + "/api/tool/description?tool=kb_search"
                        + "&device_id=" + url_encode_minimal(device_id)
                        + "&mac_address=" + url_encode_minimal(mac_address);
        kb_description_last_request_url_ = url;
        ESP_LOGI(TAG, "[KB_DESC] fetch begin, device_id=%s, mac=%s", device_id.c_str(), mac_address.c_str());
        ESP_LOGI(TAG, "[KB_DESC] request url: %s", url.c_str());
        ESP_LOGI(TAG, "开始获取远程知识库工具提示词: %s", url.c_str());

        http->SetHeader("Accept", "application/json");
        ApplyDeviceMcpAuthorization(*http, auth_token_);
        if (!http->Open("GET", url)) {
            kb_description_last_error_ = "http_open_failed";
            ESP_LOGW(TAG, "[KB_DESC] fetch failed: http open failed");
            ESP_LOGW(TAG, "获取远程知识库工具提示词失败：HTTP打开失败，使用默认提示词");
            return default_kb_description;
        }

        int status_code = http->GetStatusCode();
        std::string response = http->ReadAll();
        http->Close();
        kb_description_last_http_status_ = status_code;
        ESP_LOGI(TAG, "[KB_DESC] response status=%d body_len=%u",
                 status_code, static_cast<unsigned>(response.size()));
        ESP_LOGI(TAG, "远程知识库工具提示词响应: status=%d, body_len=%u",
                 status_code, static_cast<unsigned>(response.size()));

        if (status_code != 200) {
            if (IsDeviceMcpAuthenticationFailure(status_code)) {
                ESP_LOGE(TAG, "Device MCP 认证失败（HTTP 401）");
            }
            kb_description_last_error_ = "http_status_" + std::to_string(status_code);
            ESP_LOGW(TAG, "[KB_DESC] fetch failed: bad http status=%d", status_code);
            ESP_LOGW(TAG, "获取远程知识库工具提示词失败：HTTP状态码=%d，使用默认提示词", status_code);
            return default_kb_description;
        }

        cJSON* resp_json = cJSON_Parse(response.c_str());
        if (!resp_json) {
            kb_description_last_error_ = "response_json_parse_failed";
            ESP_LOGW(TAG, "[KB_DESC] fetch failed: response json parse failed");
            ESP_LOGW(TAG, "获取远程知识库工具提示词失败：响应JSON解析失败，使用默认提示词");
            return default_kb_description;
        }

        cJSON* success = cJSON_GetObjectItem(resp_json, "success");
        cJSON* description = cJSON_GetObjectItem(resp_json, "description");

        if (success && cJSON_IsTrue(success) && description && cJSON_IsString(description) && description->valuestring) {
            std::string result = description->valuestring;
            cJSON_Delete(resp_json);
            if (!result.empty()) {
                kb_description_remote_success_ = true;
                kb_description_source_ = "remote";
                kb_description_last_error_.clear();
                ESP_LOGI(TAG, "[KB_DESC] fetch success, description_len=%u",
                         static_cast<unsigned>(result.size()));
                ESP_LOGI(TAG, "获取远程知识库工具提示词成功，description_len=%u",
                         static_cast<unsigned>(result.size()));
                return result;
            }
            kb_description_last_error_ = "empty_description";
            ESP_LOGW(TAG, "[KB_DESC] fetch failed: empty description");
            ESP_LOGW(TAG, "远程知识库工具提示词为空，使用默认提示词");
            return default_kb_description;
        }

        kb_description_last_error_ = "invalid_response_fields";
        ESP_LOGW(TAG, "[KB_DESC] fetch failed: invalid response fields");
        ESP_LOGW(TAG, "远程知识库工具提示词响应无有效 description 字段，使用默认提示词");
        cJSON_Delete(resp_json);
        return default_kb_description;
    } catch (const std::exception& e) {
        kb_description_last_error_ = std::string("exception:") + e.what();
        ESP_LOGE(TAG, "[KB_DESC] fetch exception: %s", e.what());
        ESP_LOGE(TAG, "获取远程知识库工具提示词异常：%s，使用默认提示词", e.what());
        return default_kb_description;
    } catch (...) {
        kb_description_last_error_ = "unknown_exception";
        ESP_LOGE(TAG, "[KB_DESC] fetch exception: unknown");
        ESP_LOGE(TAG, "获取远程知识库工具提示词未知异常，使用默认提示词");
        return default_kb_description;
    }
}

void BoardMcp::EnsureKbDescriptionFetchedAfterConnect() {
    // 该方法设计为“每次开机仅执行一次”：
    // 1. 首次联网注册成功后，拉取远程 description
    // 2. 将结果缓存到 cached_kb_description_
    // 3. 把已注册的 self.kb.search 工具 description 动态更新为最新值
    // 4. 后续本次开机内再次连接成功时直接跳过，避免重复请求
    std::lock_guard<std::mutex> lock(kb_description_mutex_);
    if (kb_description_fetched_this_boot_) {
        ESP_LOGI(TAG, "[KB_DESC] skip: already fetched this boot");
        ESP_LOGI(TAG, "远程知识库工具提示词本次开机已获取，跳过重复获取");
        return;
    }

    kb_description_fetch_attempted_ = true;
    kb_description_applied_ = false;
    ESP_LOGI(TAG, "首次联网成功，开始拉取 kb_search 远程提示词");
    ESP_LOGI(TAG, "[KB_DESC] ensure begin: fetch after connect");
    std::string default_kb_description = GetDefaultKbDescription();
    cached_kb_description_ = FetchRemoteKbDescription(default_kb_description);
    kb_description_fetched_this_boot_ = true;
    if (!kb_description_remote_success_) {
        kb_description_source_ = "default";
    }

    auto& mcp_server = McpServer::GetInstance();
    if (mcp_server.UpdateToolDescription("self.kb.search", cached_kb_description_)) {
        kb_description_applied_ = true;
        ESP_LOGI(TAG, "[KB_DESC] description applied: source=%s, len=%u",
                 kb_description_source_.c_str(), static_cast<unsigned>(cached_kb_description_.size()));
        ESP_LOGI(TAG, "已更新 self.kb.search 的工具提示词");
    } else {
        kb_description_last_error_ = "update_tool_description_failed";
        ESP_LOGW(TAG, "[KB_DESC] description apply failed: tool update failed");
        ESP_LOGW(TAG, "更新 self.kb.search 的工具提示词失败");
    }
}

void BoardMcp::InitializeTools() {
    auto& mcp_server = McpServer::GetInstance();
    auto add_tool = [this, &mcp_server](const std::string& name, const std::string& description,
        const PropertyList& properties, std::function<ReturnValue(const PropertyList&)> callback) {
        auto guarded = [state = callback_state_, callback = std::move(callback)](const PropertyList& args) -> ReturnValue {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->alive) return std::string("{\"success\":false,\"error\":\"Device MCP stopped\"}");
            return callback(args);
        };
        auto* tool = new McpTool(name, description, properties, std::move(guarded));
        tool->set_background(true);
        mcp_server.AddTool(tool);
    };
    
    // ============ 设备连接工具 ============
    add_tool("self.device.connect",
        "检查设备与远程 MCP 服务的连通性并执行设备注册。\n"
        "适用场景：首次接入、连接异常恢复、调用远程 MCP 工具前的连通性预检查。\n"
        "返回结果包含 success 和 message，可用于判断当前设备是否已成功接入系统。",
        PropertyList(),
        [this](const PropertyList& properties) -> ReturnValue {
            bool success = ConnectAndRegisterDevice();
            cJSON* result = cJSON_CreateObject();
            cJSON_AddBoolToObject(result, "success", success);
            cJSON_AddStringToObject(result, "message", success ? "设备连接成功" : "设备连接失败");
            
            char* json_str = cJSON_PrintUnformatted(result);
            std::string result_str(json_str);
            cJSON_free(json_str);
            cJSON_Delete(result);
            
            return result_str;
        });

    // ============ 知识库检索工具 ============
    std::string default_kb_description = GetDefaultKbDescription();
    cached_kb_description_ = default_kb_description;
    kb_description_source_ = "default";
    kb_description_applied_ = false;
    kb_description_last_error_.clear();

    add_tool("self.kb.search",
        default_kb_description,
        PropertyList({
            Property("query", kPropertyTypeString),
            Property("top_k", kPropertyTypeInteger, 3, 1, 20),
            Property("max_chars", kPropertyTypeInteger, 900, 100, 5000)
        }),
        [this](const PropertyList& properties) -> ReturnValue {
            cJSON* args = cJSON_CreateObject();
            
            auto query = properties["query"].value<std::string>();
            auto top_k = properties["top_k"].value<int>();
            auto max_chars = properties["max_chars"].value<int>();
            
            cJSON_AddStringToObject(args, "query", query.c_str());
            cJSON_AddNumberToObject(args, "top_k", top_k);
            cJSON_AddNumberToObject(args, "max_chars", max_chars);
            
            return CallRemoteMcp("kb_search", args);
        });

    add_tool("self.kb.prompt_status",
        "查询知识库检索工具提示词的当前状态，用于确认是否执行过联网后拉取、是否成功拿到远程提示词、以及是否已替换到 self.kb.search。",
        PropertyList(),
        [this](const PropertyList& properties) -> ReturnValue {
            std::lock_guard<std::mutex> lock(kb_description_mutex_);

            cJSON* info = cJSON_CreateObject();
            cJSON_AddBoolToObject(info, "fetch_attempted", kb_description_fetch_attempted_);
            cJSON_AddBoolToObject(info, "fetched_this_boot", kb_description_fetched_this_boot_);
            cJSON_AddBoolToObject(info, "remote_fetch_success", kb_description_remote_success_);
            cJSON_AddBoolToObject(info, "description_applied", kb_description_applied_);
            cJSON_AddStringToObject(info, "description_source", kb_description_source_.c_str());
            cJSON_AddNumberToObject(info, "current_description_length", static_cast<double>(cached_kb_description_.size()));
            cJSON_AddNumberToObject(info, "default_description_length", static_cast<double>(GetDefaultKbDescription().size()));
            cJSON_AddNumberToObject(info, "last_http_status", kb_description_last_http_status_);
            cJSON_AddStringToObject(info, "last_request_url", kb_description_last_request_url_.c_str());
            cJSON_AddStringToObject(info, "last_error", kb_description_last_error_.c_str());
            cJSON_AddStringToObject(info, "device_id", Board::GetInstance().GetUuid().c_str());
            cJSON_AddStringToObject(info, "mac_address", GetMacAddress().c_str());

            std::string preview = cached_kb_description_.substr(0, 120);
            cJSON_AddStringToObject(info, "description_preview", preview.c_str());

            char* json_str = cJSON_PrintUnformatted(info);
            std::string result(json_str);
            cJSON_free(json_str);
            cJSON_Delete(info);

            return result;
        });

    // ============ 通用 MCP 工具调用 ============
    add_tool("self.mcp.call",
        "调用远程 MCP 服务的任意工具。\n"
        "仅在没有专用本地工具可用时使用；优先使用语义更明确的本地工具，如知识库检索、连接检查、设备状态查询等。\n"
        "参数说明：tool_name 为远程工具名，arguments 为 JSON 字符串。",
        PropertyList({
            Property("tool_name", kPropertyTypeString),
            Property("arguments", kPropertyTypeString, std::string("{}"))
        }),
        [this](const PropertyList& properties) -> ReturnValue {
            auto tool_name = properties["tool_name"].value<std::string>();
            auto arguments_str = properties["arguments"].value<std::string>();
            
            cJSON* args = cJSON_Parse(arguments_str.c_str());
            if (!cJSON_IsObject(args)) {
                cJSON_Delete(args);
                return std::string("{\"success\":false,\"error\":\"arguments must be a JSON object\"}");
            }
            
            return CallRemoteMcp(tool_name, args);
        });

    // ============ 系统工具 ============
    add_tool("self.system.reconfigure_wifi",
        "重置当前 WiFi 配置并让设备重新进入配网模式。\n"
        "适用于网络异常、需要切换热点或重新绑定网络的场景。",
        PropertyList(),
        [](const PropertyList& properties) -> ReturnValue {
            auto& board = static_cast<DualNetworkBoard&>(Board::GetInstance());
            if (board.GetNetworkType() != NetworkType::WIFI) {
                board.SwitchNetworkType();
            }
            if (board.GetNetworkType() != NetworkType::WIFI) return false;
            auto& wifi_board = static_cast<WifiBoard&>(board.GetCurrentBoard());
            wifi_board.ResetWifiConfiguration();
            return true;
        });

    add_tool("self.device.info",
        "获取当前设备的基础身份信息，包括设备编号、MAC 地址、板型和 user_agent。",
        PropertyList(),
        [this](const PropertyList& properties) -> ReturnValue {
            std::string device_id = Board::GetInstance().GetUuid();
            std::string mac_address = GetMacAddress();
            
            cJSON* info = cJSON_CreateObject();
            cJSON_AddStringToObject(info, "device_id", device_id.c_str());
            cJSON_AddStringToObject(info, "mac_address", mac_address.c_str());
            cJSON_AddStringToObject(info, "board", BOARD_NAME);
            cJSON_AddStringToObject(info, "user_agent", SystemInfo::GetUserAgent().c_str());
            
            char* json_str = cJSON_PrintUnformatted(info);
            std::string result(json_str);
            cJSON_free(json_str);
            cJSON_Delete(info);
            
            return result;
        });
    
    add_tool("self.mcp.check",
        "检查远程 MCP 服务是否可达，并验证当前设备是否可以成功注册连接。",
        PropertyList(),
        [this](const PropertyList& properties) -> ReturnValue {
            bool service_reachable = CheckMcpServiceReachability();
            bool device_connected = false;
            
            if (service_reachable) {
                device_connected = ConnectAndRegisterDevice();
            }
            
            cJSON* info = cJSON_CreateObject();
            cJSON_AddBoolToObject(info, "service_reachable", service_reachable);
            cJSON_AddBoolToObject(info, "device_connected", device_connected);
            cJSON_AddBoolToObject(info, "connected", service_reachable && device_connected);
            cJSON_AddStringToObject(info, "server", server_base_.c_str());
            
            char* json_str = cJSON_PrintUnformatted(info);
            std::string result(json_str);
            cJSON_free(json_str);
            cJSON_Delete(info);
            
            return result;
        });

    add_tool("self.system.time_info",
        "获取系统本地时间、UTC 时间和时间戳，用于排查时间同步、鉴权过期或日志对时问题。",
        PropertyList(),
        [](const PropertyList& properties) -> ReturnValue {
            time_t now = time(NULL);
            struct tm timeinfo;
            
            localtime_r(&now, &timeinfo);
            char local_time[64];
            strftime(local_time, sizeof(local_time), "%Y-%m-%d %H:%M:%S", &timeinfo);
            
            gmtime_r(&now, &timeinfo);
            char utc_time[64];
            strftime(utc_time, sizeof(utc_time), "%Y-%m-%d %H:%M:%S", &timeinfo);
            
            cJSON* info = cJSON_CreateObject();
            cJSON_AddNumberToObject(info, "timestamp_sec", (double)now);
            cJSON_AddNumberToObject(info, "timestamp_ms", (double)now * 1000);
            cJSON_AddStringToObject(info, "local_time", local_time);
            cJSON_AddStringToObject(info, "utc_time", utc_time);
            
            char* json_str = cJSON_PrintUnformatted(info);
            std::string result(json_str);
            cJSON_free(json_str);
            cJSON_Delete(info);
            
            return result;
        });
    
    // ============ 聊天会话管理工具 ============
    add_tool("self.chat.sync_control",
        "启用或禁用聊天记录同步功能，用于控制会话消息是否继续上传或同步。",
        PropertyList({
            Property("enabled", kPropertyTypeBoolean, true)
        }),
        [this](const PropertyList& properties) -> ReturnValue {
            if (chat_session_manager_) {
                chat_session_manager_->SetSyncEnabled(properties["enabled"].value<bool>());
                return chat_session_manager_->IsSyncEnabled() ? "聊天记录同步已启用" : "聊天记录同步已禁用";
            }
            return "会话管理器未初始化";
        });
    
    add_tool("self.chat.end_session",
        "结束当前聊天会话，并触发会话总结生成或收尾处理。",
        PropertyList(),
        [this](const PropertyList& properties) -> ReturnValue {
            if (chat_session_manager_) {
                chat_session_manager_->UserEndChatSession();
                return "会话已结束，总结生成中...";
            }
            return "会话管理器未初始化";
        });
    
    add_tool("self.chat.queue_status",
        "获取聊天记录缓存队列状态，包括队列长度、当前会话 ID、同步开关和消息数量。",
        PropertyList(),
        [this](const PropertyList& properties) -> ReturnValue {
            if (!chat_session_manager_) {
                return "{\"error\":\"会话管理器未初始化\"}";
            }
            
            cJSON* info = cJSON_CreateObject();
            cJSON_AddNumberToObject(info, "queue_size", chat_session_manager_->GetQueueSize());
            cJSON_AddStringToObject(info, "current_session", chat_session_manager_->GetCurrentSessionId().c_str());
            cJSON_AddBoolToObject(info, "sync_enabled", chat_session_manager_->IsSyncEnabled());
            cJSON_AddNumberToObject(info, "message_count", chat_session_manager_->GetCurrentSessionMessageCount());
            
            char* json_str = cJSON_PrintUnformatted(info);
            std::string result(json_str);
            cJSON_free(json_str);
            cJSON_Delete(info);
            
            return result;
        });
    
    add_tool("self.device.status",
        "获取或上报设备状态，可用于查询当前 MCP/WiFi 连接情况，发送业务状态，或主动执行心跳检查。",
        PropertyList({
            Property("action", kPropertyTypeString, std::string("get")),
            Property("status", kPropertyTypeString, std::string(""))
        }),
        [this](const PropertyList& properties) -> ReturnValue {
            auto action = properties["action"].value<std::string>();
            auto status = properties["status"].value<std::string>();
            
            cJSON* result = cJSON_CreateObject();
            
            if (action == "get") {
                cJSON_AddBoolToObject(result, "mcp_connected", mcp_connected_);
                cJSON_AddBoolToObject(result, "wifi_connected", WifiStation::GetInstance().IsConnected());
                cJSON_AddStringToObject(result, "server", server_base_.c_str());
                
                std::string device_id = Board::GetInstance().GetUuid();
                std::string mac_address = GetMacAddress();
                cJSON_AddStringToObject(result, "device_id", device_id.c_str());
                cJSON_AddStringToObject(result, "mac_address", mac_address.c_str());
                
            } else if (action == "set" && !status.empty()) {
                bool success = SendDeviceStatus(status);
                cJSON_AddBoolToObject(result, "success", success);
                cJSON_AddStringToObject(result, "status_sent", status.c_str());
                
            } else if (action == "heartbeat") {
                bool service_ok = CheckMcpServiceReachability();
                bool heartbeat_ok = false;
                
                if (service_ok) {
                    heartbeat_ok = SendDeviceStatus("heartbeat");
                    mcp_connected_ = heartbeat_ok;
                } else {
                    mcp_connected_ = false;
                }
                
                cJSON_AddBoolToObject(result, "service_reachable", service_ok);
                cJSON_AddBoolToObject(result, "heartbeat_success", heartbeat_ok);
                cJSON_AddBoolToObject(result, "mcp_connected", mcp_connected_);
                
            } else if (action == "check") {
                bool service_reachable = CheckMcpServiceReachability();
                cJSON_AddBoolToObject(result, "service_reachable", service_reachable);
                cJSON_AddBoolToObject(result, "mcp_connected", mcp_connected_);
                cJSON_AddBoolToObject(result, "wifi_connected", WifiStation::GetInstance().IsConnected());
                
            } else {
                cJSON_AddBoolToObject(result, "success", false);
                cJSON_AddStringToObject(result, "error", "无效的操作或参数");
            }
            
            char* json_str = cJSON_PrintUnformatted(result);
            std::string result_str(json_str);
            cJSON_free(json_str);
            cJSON_Delete(result);
            
            return result_str;
        });
    
    ESP_LOGI(TAG, "MCP tools registered successfully (including chat session management)");
}
