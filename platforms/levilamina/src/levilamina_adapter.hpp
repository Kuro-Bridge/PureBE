#pragma once

#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"

#include <functional>
#include <string_view>

namespace kurobridge::purebe::levilamina {

// LeviLamina 平台日志桥接骨架（后续接入 ll::io::Logger）。
class LeviLaminaLogger final : public core::server::KbLogger {
public:
    void log(core::server::LogLevel level, std::string_view message) override;
};

// LeviLamina 平台能力适配骨架（原生 C++ Mod 入口，零 LSE / Node.js 依赖）。
class LeviLaminaAdapter final : public core::business::PlatformAdapter {
public:
    [[nodiscard]] std::string_view platform_name() const noexcept override;
    void run_on_main_thread(std::function<void()> task) override;
    void broadcast_message(std::string_view message) override;
    [[nodiscard]] core::business::CommandResult execute_command(std::string_view command) override;
};

} // namespace kurobridge::purebe::levilamina
