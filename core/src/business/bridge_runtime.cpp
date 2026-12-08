#include "kurobridge/purebe/core/business/bridge_runtime.hpp"

#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"

#include <string>

namespace kurobridge::purebe::core::business {

BridgeRuntime::BridgeRuntime(
    PlatformAdapter& adapter,
    server::KbLogger& logger,
    std::unique_ptr<server::WsServer> ws_server)
    : adapter_(adapter),
      logger_(logger),
      ws_server_(ws_server ? std::move(ws_server) : std::make_unique<server::NoopWsServer>()) {}

BridgeRuntime::~BridgeRuntime() {
    stop();
}

bool BridgeRuntime::start(const PureConfig& config) {
    if (state_ == RuntimeState::Running) {
        logger_.warn("BridgeRuntime 已处于运行状态，忽略重复启动");
        return false;
    }

    if (!ws_server_->start(config.ws)) {
        logger_.error("WS 服务端启动失败");
        return false;
    }

    config_ = config;
    state_ = RuntimeState::Running;

    const std::string info = std::string("PureBE 运行时已启动，平台=") +
                             std::string(adapter_.platform_name()) +
                             "，协议=" + std::string(protocol::ProtocolVersions::kProtocolName) +
                             "@" + std::string(protocol::ProtocolVersions::kProtocolVersion);
    logger_.info(info);
    return true;
}

void BridgeRuntime::stop() {
    if (state_ == RuntimeState::Stopped) {
        return;
    }

    ws_server_->stop();
    state_ = RuntimeState::Stopped;
    logger_.info("PureBE 运行时已停止");
}

bool BridgeRuntime::reload(const PureConfig& config) {
    stop();
    return start(config);
}

} // namespace kurobridge::purebe::core::business
