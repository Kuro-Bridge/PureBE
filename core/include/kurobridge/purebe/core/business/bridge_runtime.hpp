#pragma once

#include "kurobridge/purebe/core/business/config.hpp"
#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"
#include "kurobridge/purebe/core/server/ws_server.hpp"

#include <memory>

namespace kurobridge::purebe::core::business {

enum class RuntimeState {
    Stopped,
    Running,
};

// 通用插件生命周期协调器：统一管理 WS 服务端启停、配置热重载与平台桥接。
class BridgeRuntime {
public:
    BridgeRuntime(
        PlatformAdapter& adapter,
        server::KbLogger& logger,
        std::unique_ptr<server::WsServer> ws_server = nullptr);

    ~BridgeRuntime();

    BridgeRuntime(const BridgeRuntime&) = delete;
    BridgeRuntime& operator=(const BridgeRuntime&) = delete;

    [[nodiscard]] bool start(const PureConfig& config);
    void stop();
    [[nodiscard]] bool reload(const PureConfig& config);

    [[nodiscard]] RuntimeState state() const noexcept { return state_; }
    [[nodiscard]] const PureConfig& config() const noexcept { return config_; }

private:
    PlatformAdapter& adapter_;
    server::KbLogger& logger_;
    std::unique_ptr<server::WsServer> ws_server_;
    PureConfig config_{};
    RuntimeState state_ = RuntimeState::Stopped;
};

} // namespace kurobridge::purebe::core::business
