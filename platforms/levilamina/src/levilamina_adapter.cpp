#include "levilamina_adapter.hpp"

#include <utility>

namespace kurobridge::purebe::levilamina {

void LeviLaminaLogger::log(core::server::LogLevel /*level*/, std::string_view /*message*/) {
    // 骨架占位：接入 LeviLamina SDK 后转发至 ll::mod::NativeMod::getLogger()。
}

std::string_view LeviLaminaAdapter::platform_name() const noexcept {
    return "levilamina";
}

void LeviLaminaAdapter::run_on_main_thread(std::function<void()> task) {
    if (task) {
        std::move(task)();
    }
}

void LeviLaminaAdapter::broadcast_message(std::string_view /*message*/) {
    // 骨架占位：接入 LeviLamina SDK 后调用广播接口。
}

core::business::CommandResult LeviLaminaAdapter::execute_command(std::string_view /*command*/) {
    // 骨架占位：接入 LeviLamina SDK 后执行服务端命令并捕获输出。
    return core::business::CommandResult{false, "LeviLamina SDK 尚未接入"};
}

} // namespace kurobridge::purebe::levilamina
