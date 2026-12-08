#include "endstone_adapter.hpp"

#include <utility>

namespace kurobridge::purebe::endstone {

void EndstoneLogger::log(core::server::LogLevel /*level*/, std::string_view /*message*/) {
    // 骨架占位：接入 Endstone SDK 后转发至 endstone::Plugin::getLogger()。
}

std::string_view EndstoneAdapter::platform_name() const noexcept {
    return "endstone";
}

void EndstoneAdapter::run_on_main_thread(std::function<void()> task) {
    if (task) {
        std::move(task)();
    }
}

void EndstoneAdapter::broadcast_message(std::string_view /*message*/) {
    // 骨架占位：接入 Endstone SDK 后调用 server.broadcastMessage(...)。
}

core::business::CommandResult EndstoneAdapter::execute_command(std::string_view /*command*/) {
    // 骨架占位：接入 Endstone SDK 后调用 server.dispatchCommand(...) 并捕获输出。
    return core::business::CommandResult{false, "Endstone SDK 尚未接入"};
}

} // namespace kurobridge::purebe::endstone
