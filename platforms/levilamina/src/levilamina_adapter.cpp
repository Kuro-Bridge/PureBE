#include "levilamina_adapter.hpp"

#include <iostream>
#include <sstream>
#include <utility>

#ifdef PUREBE_LEVILAMINA_WITH_SDK
#include <ll/api/service/Bedrock.h>
#include <ll/api/thread/ServerThreadExecutor.h>
#include <mc/server/commands/CommandContext.h>
#include <mc/server/commands/MinecraftCommands.h>
#include <mc/server/commands/ServerCommandOrigin.h>
#include <mc/world/Minecraft.h>
#include <mc/world/actor/player/Player.h>
#include <mc/world/level/Level.h>
#endif

namespace kurobridge::purebe::levilamina {

namespace {

std::string_view level_tag(core::server::LogLevel level) noexcept {
    switch (level) {
    case core::server::LogLevel::Debug:
        return "DEBUG";
    case core::server::LogLevel::Info:
        return "INFO";
    case core::server::LogLevel::Warn:
        return "WARN";
    case core::server::LogLevel::Error:
        return "ERROR";
    }
    return "INFO";
}

} // namespace

void LeviLaminaLogger::log(core::server::LogLevel level, std::string_view message) {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    if (logger_ != nullptr) {
        const std::string text(message);
        switch (level) {
        case core::server::LogLevel::Debug:
            logger_->debug("{}", text);
            break;
        case core::server::LogLevel::Info:
            logger_->info("{}", text);
            break;
        case core::server::LogLevel::Warn:
            logger_->warn("{}", text);
            break;
        case core::server::LogLevel::Error:
            logger_->error("{}", text);
            break;
        }
        return;
    }
#else
    if (fallback_sink_) {
        fallback_sink_(level, message);
        return;
    }
#endif
    auto& stream = (level == core::server::LogLevel::Warn || level == core::server::LogLevel::Error)
                       ? std::cerr
                       : std::cout;
    stream << "[PureBE/LeviLamina][" << level_tag(level) << "] " << message << '\n' << std::flush;
}

#ifdef PUREBE_LEVILAMINA_WITH_SDK
LeviLaminaAdapter::LeviLaminaAdapter(ll::mod::NativeMod* mod)
    : started_at_(std::chrono::steady_clock::now()), mod_(mod) {}

void LeviLaminaAdapter::attach_mod(ll::mod::NativeMod* mod) {
    std::lock_guard<std::mutex> lock(mod_mutex_);
    mod_ = mod;
    started_at_ = std::chrono::steady_clock::now();
}

void LeviLaminaAdapter::detach_mod() noexcept {
    std::lock_guard<std::mutex> lock(mod_mutex_);
    mod_ = nullptr;
}
#else
LeviLaminaAdapter::LeviLaminaAdapter() : started_at_(std::chrono::steady_clock::now()) {}
#endif

std::string_view LeviLaminaAdapter::platform_name() const noexcept {
    return "levilamina";
}

void LeviLaminaAdapter::run_on_main_thread(std::function<void()> task) {
    if (!task) {
        return;
    }

#ifdef PUREBE_LEVILAMINA_WITH_SDK
    ll::thread::ServerThreadExecutor::getDefault().execute(std::move(task));
#else
    std::move(task)();
#endif
}

void LeviLaminaAdapter::broadcast_message(std::string_view message) {
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    std::string owned(message);
    run_on_main_thread([owned = std::move(owned)]() {
        if (auto level = ll::service::getLevel()) {
            level->forEachPlayer([&owned](Player& player) {
                player.sendMessage(owned);
                return true;
            });
        }
    });
#else
    (void)message;
#endif
}

core::business::CommandResult LeviLaminaAdapter::execute_command(std::string_view command) {
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    if (auto mc = ll::service::getMinecraft()) {
        const auto level = ll::service::getLevel();
        if (!level) {
            return core::business::CommandResult{false, "BDS Level 尚未就绪"};
        }
        auto origin = std::make_unique<ServerCommandOrigin>("KuroBridgePureBE", level->asServer(),
                                                            CommandPermissionLevel::Owner, 0);
        CommandContext ctx(std::string(command), std::move(origin));
        const auto res = mc->getCommands().executeCommand(ctx, false);
        return core::business::CommandResult{
            res.mSuccessCount > 0,
            res.mSuccessCount > 0 ? "命令已执行" : ("命令执行失败: " + std::string(command)),
        };
    }
    return core::business::CommandResult{false, "BDS Minecraft 实例不可用"};
#else
    (void)command;
    return core::business::CommandResult{false, "LeviLamina SDK 尚未接入"};
#endif
}

std::string LeviLaminaAdapter::server_version() const {
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    std::lock_guard<std::mutex> lock(mod_mutex_);
    if (mod_ != nullptr) {
        return "LeviLamina (" + mod_->getName() + ")";
    }
#endif
    return "levilamina-0.1.0";
}

std::vector<core::business::PlayerInfo> LeviLaminaAdapter::online_players() const {
    std::vector<core::business::PlayerInfo> result;
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    if (auto level = ll::service::getLevel()) {
        level->forEachPlayer([&result](Player& player) {
            core::business::PlayerInfo info{};
            info.name = player.getRealName();
            const std::string xuid = player.getXuid();
            if (!xuid.empty()) {
                info.xuid = xuid;
            }
            result.push_back(std::move(info));
            return true;
        });
    }
#endif
    return result;
}

core::business::ServerStatusInfo LeviLaminaAdapter::server_status() const {
    core::business::ServerStatusInfo info{};
    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - started_at_);
    info.uptime_seconds = elapsed.count() > 0 ? static_cast<std::uint64_t>(elapsed.count()) : 0U;
    info.players = online_players();
    info.online_players = static_cast<std::uint64_t>(info.players.size());
    info.tps = 20.0;
    return info;
}

std::string LeviLaminaAdapter::sanitize_player_argument(std::string_view player_name) {
    std::string cleaned;
    cleaned.reserve(player_name.size());
    for (const char ch : player_name) {
        if (ch == '"' || ch == '\r' || ch == '\n') {
            continue;
        }
        cleaned.push_back(ch);
    }
    return cleaned;
}

core::business::CommandResult LeviLaminaAdapter::whitelist_add(std::string_view player_name) {
    return execute_command("allowlist add \"" + sanitize_player_argument(player_name) + "\"");
}

core::business::CommandResult LeviLaminaAdapter::whitelist_remove(std::string_view player_name) {
    return execute_command("allowlist remove \"" + sanitize_player_argument(player_name) + "\"");
}

std::vector<std::string> LeviLaminaAdapter::whitelist_list() {
    const auto result = execute_command("allowlist list");
    if (!result.success || result.output.empty()) {
        return {};
    }
    std::vector<std::string> lines;
    std::istringstream iss(result.output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            lines.push_back(std::move(line));
        }
    }
    return lines;
}

} // namespace kurobridge::purebe::levilamina
