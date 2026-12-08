#pragma once

#include "kurobridge/purebe/core/server/ws_server.hpp"

#include <string>

namespace kurobridge::purebe::core::business {

// PureBE 核心配置模型骨架（不含任何 Node / embedded / IPC 段）。
struct PureConfig {
    std::string server_id = "be-server";
    std::string token;
    server::WsServerConfig ws{};
    bool debug = false;
};

} // namespace kurobridge::purebe::core::business
