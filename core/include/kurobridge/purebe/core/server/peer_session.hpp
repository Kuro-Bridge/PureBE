#pragma once

#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "kurobridge/purebe/core/server/business_hooks.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::server {

// RFC 6455 与 kurobridge-ws 规范关闭码常量（对齐 PureJE PeerSession）。
struct WsCloseCodes {
    static constexpr std::uint16_t kNormal = 1000;
    static constexpr std::uint16_t kGoingAway = 1001;       // 空闲超时 / 服务端正常关服
    static constexpr std::uint16_t kProtocolError = 1002;   // 版本不匹配 / 非法 hello / hello 超时
    static constexpr std::uint16_t kPolicyViolation = 1008; // token 鉴权失败
    static constexpr std::uint16_t kMessageTooBig = 1009;   // 单帧超过最大长度限制
};

// 底层连接传输抽象，便于 PeerSession 脱离真实 socket 独立单测。
class WsConnection {
  public:
    virtual ~WsConnection() = default;

    virtual void send_text(std::string_view text) = 0;
    virtual void close(std::uint16_t code, std::string_view reason) = 0;
    [[nodiscard]] virtual bool is_open() const noexcept = 0;
};

// 单个 WS 服务端共享的会话配置（构造时固化）。
struct SessionConfig {
    std::string server_id = "purebe";
    std::string server_version = "0.1.0";
    std::string token;                          // 空串表示不鉴权，全部放行
    std::uint64_t hello_timeout_ms = 10000;     // 0 表示禁用 hello 超时检测
    std::uint64_t idle_timeout_ms = 30000;      // 0 表示禁用空闲超时检测
    std::size_t command_chunk_threshold = 1500; // 0 表示禁用长输出自动分段
    std::vector<std::string> server_capabilities = {
        std::string(protocol::ProtocolVersions::kCapabilityCommandStreaming),
    };
};

// 会话生命周期状态：AwaitingHello -> Established (-> Closed)。
enum class SessionState {
    AwaitingHello,
    Established,
    Closed,
};

// 单连接协议状态机：负责握手校验、常量时间鉴权、超时检查、入站帧分发与未知帧容忍。
class PeerSession {
  public:
    using Clock = std::chrono::steady_clock;

    PeerSession(WsConnection& connection, const SessionConfig& config, BusinessHooks& hooks,
                KbLogger& logger, Clock::time_point connected_at = Clock::now());

    // 文本帧入口（由 WS I/O 线程串行调用）。任何入帧都会重置空闲计时。
    void on_text_message(std::string_view text, Clock::time_point now = Clock::now());

    // 传输层活跃信号（如收到 RFC 6455 Ping/Pong 或被丢弃的二进制帧），用于重置空闲计时。
    void on_activity(Clock::time_point now = Clock::now()) noexcept;

    // 周期超时驱动（由 WS I/O 循环定期调用）：检测 hello 超时与空闲超时。
    void check_timeouts(Clock::time_point now = Clock::now());

    // 连接关闭通知：落定 Closed 状态并在曾握手成功时触发 on_peer_disconnected。
    void on_close();

    // 服务端主动关停：发送 close 1001 "server shutdown"。
    void shutdown();

    // 向已就绪连接发送文本/帧（可跨线程调用）。
    [[nodiscard]] bool send_text(std::string_view text);
    [[nodiscard]] bool send_frame(const protocol::Frame& frame);

    [[nodiscard]] SessionState state() const noexcept {
        return state_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool established() const noexcept {
        return state() == SessionState::Established;
    }

    [[nodiscard]] const std::string& peer_id() const noexcept {
        return peer_id_;
    }

    [[nodiscard]] const std::vector<std::string>& negotiated_capabilities() const noexcept {
        return negotiated_capabilities_;
    }

    // 常量时间字符串比对（供 token 鉴权与单元测试使用）。
    [[nodiscard]] static bool constant_time_equals(std::string_view expected,
                                                   std::string_view actual) noexcept;

  private:
    void handle_hello(const std::string& request_id, const protocol::HelloBody& body);
    void reject_hello(const std::string& request_id, std::string_view error, std::string_view code,
                      std::uint16_t close_code);
    [[nodiscard]] bool handle_established_frame(const protocol::Frame& frame);
    void handle_unknown_frame(const protocol::Frame& frame);
    void handle_command(const std::string& request_id, const protocol::CommandBody& body);
    void send_command_result(const std::string& request_id,
                             const protocol::CommandResultBody& body);
    void answer_query(const std::string& request_id, protocol::QueryKind kind);
    [[nodiscard]] std::vector<std::string>
    negotiate_capabilities(const std::optional<std::vector<std::string>>& client_caps) const;
    [[nodiscard]] bool has_capability(std::string_view capability) const noexcept;
    [[nodiscard]] std::string describe_peer() const;

    WsConnection& connection_;
    const SessionConfig& config_;
    BusinessHooks& hooks_;
    KbLogger& logger_;

    std::atomic<SessionState> state_{SessionState::AwaitingHello};
    Clock::time_point connected_at_;
    Clock::time_point last_activity_at_;
    bool timeout_triggered_ = false;
    bool close_notified_ = false;
    std::string peer_id_;
    std::vector<std::string> negotiated_capabilities_;
};

} // namespace kurobridge::purebe::core::server
