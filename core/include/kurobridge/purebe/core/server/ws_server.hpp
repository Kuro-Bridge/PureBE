#pragma once

#include <cstdint>
#include <string>

namespace kurobridge::purebe::core::server {

struct WsServerConfig {
    std::string host = "127.0.0.1";
    std::uint16_t port = 25575;
    std::string path = "/kurobridge";
    bool tls_enabled = false;
};

// kurobridge-ws 服务端抽象接口。
// MC 服务端永远作为 WS 服务端等待对端连入，具体网络实现将在后续模块接入。
class WsServer {
public:
    virtual ~WsServer() = default;

    [[nodiscard]] virtual bool start(const WsServerConfig& config) = 0;
    virtual void stop() = 0;
    [[nodiscard]] virtual bool is_running() const noexcept = 0;
};

// 骨架默认占位实现：仅维护启停状态，不打开真实监听端口。
class NoopWsServer final : public WsServer {
public:
    [[nodiscard]] bool start(const WsServerConfig& config) override;
    void stop() override;
    [[nodiscard]] bool is_running() const noexcept override;

    [[nodiscard]] const WsServerConfig& last_config() const noexcept { return last_config_; }

private:
    bool running_ = false;
    WsServerConfig last_config_{};
};

} // namespace kurobridge::purebe::core::server
