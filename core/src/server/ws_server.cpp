#include "kurobridge/purebe/core/server/ws_server.hpp"

namespace kurobridge::purebe::core::server {

bool NoopWsServer::start(const WsServerConfig& config) {
    if (running_) {
        return false;
    }
    last_config_ = config;
    running_ = true;
    return true;
}

void NoopWsServer::stop() {
    running_ = false;
}

bool NoopWsServer::is_running() const noexcept {
    return running_;
}

} // namespace kurobridge::purebe::core::server
