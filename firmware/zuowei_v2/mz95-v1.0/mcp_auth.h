#pragma once

#include <string>

/**
 * @brief 为当前板型的所有 Device MCP HTTP 请求添加统一 Bearer Token。
 *
 * 调用约束：必须在 HttpClient::Open() 前调用，覆盖探活、注册、心跳、知识库、
 * 会话开始、消息同步和会话结束。Token 只能进入 Authorization 请求头，禁止写入
 * URL、请求体或日志。Token 为空时不添加请求头，服务端会返回 401，便于通过
 * 脱敏状态码定位配置问题。
 *
 * @param http 即将发起 Device MCP 请求的 HTTP 客户端。
 * @param auth_token 来自板型 config.h 的固定共享 Token，不得记录其值。
 */
template <typename HttpClient>
inline void ApplyDeviceMcpAuthorization(HttpClient& http, const std::string& auth_token) {
    http.SetTimeout(5000);
    if (!auth_token.empty()) {
        http.SetHeader("Authorization", "Bearer " + auth_token);
    }
}

inline bool IsDeviceMcpAuthenticationFailure(int status_code) {
    // 只按状态码标识认证失败，调用方日志不得附带 Token 或 Authorization 请求头。
    return status_code == 401;
}
