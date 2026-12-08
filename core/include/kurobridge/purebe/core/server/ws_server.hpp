#pragma once

#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "kurobridge/purebe/core/server/business_hooks.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"
#include "kurobridge/purebe/core/server/peer_session.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::server {

struct WsServerConfig {
    std::string host = "127.0.0.1";
    std::uint16_t port = 25575;
    std::string path = "/kurobridge";
    bool tls_enabled = false;
    std::string subprotocol = std::string(protocol::ProtocolVersions::kWsSubprotocol);
    std::size_t max_frame_size = 1024U * 1024U; // 单帧最大负载上限（默认 1 MiB）
    SessionConfig session{};
};

// kurobridge-ws 服务端抽象接口。
// MC 服务端永远作为 WS 服务端等待对端连入。
class WsServer {
  public:
    virtual ~WsServer() = default;

    [[nodiscard]] virtual bool start(const WsServerConfig& config) = 0;
    virtual void stop() = 0;
    [[nodiscard]] virtual bool is_running() const noexcept = 0;

    // 实际监听端口（当 config.port == 0 时由操作系统分配）。
    [[nodiscard]] virtual std::uint16_t bound_port() const noexcept {
        return 0;
    }

    // 向全部已就绪（Established）对端广播出站事件帧，返回成功投递的对端数量。
    [[nodiscard]] virtual std::size_t broadcast(const protocol::Frame& frame) {
        return broadcast_text(protocol::FrameCodec::encode(frame));
    }

    // 向全部已就绪对端广播已编码的线文本，返回成功投递的对端数量。
    [[nodiscard]] virtual std::size_t broadcast_text(std::string_view text) {
        (void)text;
        return 0;
    }

    // 当前已握手就绪的对端数量。
    [[nodiscard]] virtual std::size_t established_count() const noexcept {
        return 0;
    }
};

// 占位实现：仅维护启停状态，不打开真实监听端口，供纯业务单测使用。
class NoopWsServer final : public WsServer {
  public:
    [[nodiscard]] bool start(const WsServerConfig& config) override;
    void stop() override;
    [[nodiscard]] bool is_running() const noexcept override;
    [[nodiscard]] std::uint16_t bound_port() const noexcept override {
        return running_ ? last_config_.port : 0;
    }

    [[nodiscard]] const WsServerConfig& last_config() const noexcept {
        return last_config_;
    }

  private:
    bool running_ = false;
    WsServerConfig last_config_{};
};

// 原生跨平台 RFC 6455 WebSocket 服务端实现（零第三方网络库）。
class NativeWsServer final : public WsServer {
  public:
    NativeWsServer(KbLogger& logger, BusinessHooks& hooks);
    ~NativeWsServer() override;

    NativeWsServer(const NativeWsServer&) = delete;
    NativeWsServer& operator=(const NativeWsServer&) = delete;

    [[nodiscard]] bool start(const WsServerConfig& config) override;
    void stop() override;
    [[nodiscard]] bool is_running() const noexcept override;
    [[nodiscard]] std::uint16_t bound_port() const noexcept override;
    [[nodiscard]] std::size_t broadcast_text(std::string_view text) override;
    [[nodiscard]] std::size_t established_count() const noexcept override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kurobridge::purebe::core::server
