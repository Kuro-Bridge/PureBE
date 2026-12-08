#pragma once

#include "kurobridge/purebe/core/protocol/messages.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::server {

// 协议层回调业务层的抽象接口（对齐 PureJE BusinessHooks，并扩展会话上下线通知）。
class BusinessHooks {
  public:
    virtual ~BusinessHooks() = default;

    // 平台 -> 游戏聊天消息（入站 chat 帧）。
    virtual void on_platform_chat(const protocol::PlatformChatBody& body) = 0;

    // 群指令执行请求（入站 command 帧）。
    // 返回 std::nullopt 表示业务层未注册命令处理器，协议层将回执 UNAVAILABLE。
    [[nodiscard]] virtual std::optional<protocol::CommandResultBody>
    on_command(const protocol::CommandBody& body) = 0;

    // 最近一帧服务器状态快照（供 query status / players 本地作答）。
    // 返回 std::nullopt 时协议层回执 UNAVAILABLE（"no status yet"）。
    [[nodiscard]] virtual std::optional<protocol::StatusSnapshot> latest_status() const = 0;

    // 当前频道绑定列表快照（供 hello_ack 与 query bindings 使用）。
    [[nodiscard]] virtual std::vector<std::string> channel_bindings() const {
        return {};
    }

    // 对端握手就绪通知（ESTABLISHED）。
    virtual void on_peer_connected(std::string_view peer_id,
                                   const std::vector<std::string>& negotiated_capabilities) {
        (void)peer_id;
        (void)negotiated_capabilities;
    }

    // 已握手对端断开通知。
    virtual void on_peer_disconnected(std::string_view peer_id) {
        (void)peer_id;
    }
};

// 默认空实现：用于纯协议测试或未接入业务回调时的兜底。
class NoopBusinessHooks : public BusinessHooks {
  public:
    void on_platform_chat(const protocol::PlatformChatBody& body) override {
        (void)body;
    }

    [[nodiscard]] std::optional<protocol::CommandResultBody>
    on_command(const protocol::CommandBody& body) override {
        (void)body;
        return std::nullopt;
    }

    [[nodiscard]] std::optional<protocol::StatusSnapshot> latest_status() const override {
        return std::nullopt;
    }
};

} // namespace kurobridge::purebe::core::server
