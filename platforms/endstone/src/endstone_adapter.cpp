#include "endstone_adapter.hpp"

#include <future>
#include <iostream>
#include <sstream>
#include <utility>

#ifdef PUREBE_ENDSTONE_WITH_SDK
#include <endstone/command/console_command_sender.h>
#include <endstone/player.h>
#include <endstone/scheduler/scheduler.h>
#endif

namespace kurobridge::purebe::endstone {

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

void EndstoneLogger::log(core::server::LogLevel level, std::string_view message) {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef PUREBE_ENDSTONE_WITH_SDK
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
            logger_->warning("{}", text);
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
    stream << "[PureBE/Endstone][" << level_tag(level) << "] " << message << '\n' << std::flush;
}

#ifdef PUREBE_ENDSTONE_WITH_SDK
EndstoneAdapter::EndstoneAdapter(::endstone::Plugin* plugin)
    : started_at_(std::chrono::steady_clock::now()), main_thread_id_(std::this_thread::get_id()),
      plugin_(plugin) {}

void EndstoneAdapter::attach_plugin(::endstone::Plugin* plugin) {
    std::lock_guard<std::mutex> lock(plugin_mutex_);
    plugin_ = plugin;
    main_thread_id_ = std::this_thread::get_id();
    started_at_ = std::chrono::steady_clock::now();
}

void EndstoneAdapter::detach_plugin() noexcept {
    std::lock_guard<std::mutex> lock(plugin_mutex_);
    plugin_ = nullptr;
}
#else
EndstoneAdapter::EndstoneAdapter()
    : started_at_(std::chrono::steady_clock::now()), main_thread_id_(std::this_thread::get_id()) {}
#endif

std::string_view EndstoneAdapter::platform_name() const noexcept {
    return "endstone";
}

void EndstoneAdapter::run_on_main_thread(std::function<void()> task) {
    if (!task) {
        return;
    }

#ifdef PUREBE_ENDSTONE_WITH_SDK
    ::endstone::Plugin* plugin_ptr = nullptr;
    {
        std::lock_guard<std::mutex> lock(plugin_mutex_);
        plugin_ptr = plugin_;
    }
    if (plugin_ptr == nullptr) {
        return;
    }
    if (std::this_thread::get_id() == main_thread_id_) {
        task();
        return;
    }
    (void)plugin_ptr->getServer().getScheduler().runTask(*plugin_ptr, std::move(task));
#else
    std::move(task)();
#endif
}

void EndstoneAdapter::broadcast_message(std::string_view message) {
#ifdef PUREBE_ENDSTONE_WITH_SDK
    std::string owned(message);
    run_on_main_thread([this, owned = std::move(owned)]() {
        std::lock_guard<std::mutex> lock(plugin_mutex_);
        if (plugin_ != nullptr) {
            plugin_->getServer().broadcastMessage(owned);
        }
    });
#else
    (void)message;
#endif
}

core::business::CommandResult EndstoneAdapter::execute_command(std::string_view command) {
#ifdef PUREBE_ENDSTONE_WITH_SDK
    ::endstone::Plugin* plugin_ptr = nullptr;
    {
        std::lock_guard<std::mutex> lock(plugin_mutex_);
        plugin_ptr = plugin_;
    }
    if (plugin_ptr == nullptr) {
        return core::business::CommandResult{false, "Endstone 插件尚未启用"};
    }

    std::string cmd(command);
    auto dispatch = [this, cmd]() -> core::business::CommandResult {
        std::lock_guard<std::mutex> lock(plugin_mutex_);
        if (plugin_ == nullptr) {
            return core::business::CommandResult{false, "Endstone 插件已停用"};
        }
        auto& server = plugin_->getServer();
        const bool ok = server.dispatchCommand(server.getCommandSender(), cmd);
        return core::business::CommandResult{
            ok,
            ok ? "命令已执行" : ("命令执行失败: " + cmd),
        };
    };

    if (std::this_thread::get_id() == main_thread_id_) {
        return dispatch();
    }

    auto promise = std::make_shared<std::promise<core::business::CommandResult>>();
    auto future = promise->get_future();
    (void)plugin_ptr->getServer().getScheduler().runTask(
        *plugin_ptr, [dispatch = std::move(dispatch), promise]() mutable {
            try {
                promise->set_value(dispatch());
            } catch (const std::exception& ex) {
                promise->set_value(core::business::CommandResult{false, ex.what()});
            }
        });

    if (future.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        return core::business::CommandResult{false, "主线程执行命令超时"};
    }
    return future.get();
#else
    (void)command;
    return core::business::CommandResult{false, "Endstone SDK 尚未接入"};
#endif
}

std::string EndstoneAdapter::server_version() const {
#ifdef PUREBE_ENDSTONE_WITH_SDK
    std::lock_guard<std::mutex> lock(plugin_mutex_);
    if (plugin_ != nullptr) {
        const auto& server = plugin_->getServer();
        return server.getName() + " " + server.getMinecraftVersion() + " (" + server.getVersion() +
               ")";
    }
#endif
    return "endstone-0.1.0";
}

std::vector<core::business::PlayerInfo> EndstoneAdapter::online_players() const {
    std::vector<core::business::PlayerInfo> result;
#ifdef PUREBE_ENDSTONE_WITH_SDK
    std::lock_guard<std::mutex> lock(plugin_mutex_);
    if (plugin_ != nullptr) {
        const auto players = plugin_->getServer().getOnlinePlayers();
        result.reserve(players.size());
        for (const auto* player : players) {
            if (player == nullptr) {
                continue;
            }
            core::business::PlayerInfo info{};
            info.name = player->getName();
            const std::string xuid = player->getXuid();
            if (!xuid.empty()) {
                info.xuid = xuid;
            } else {
                info.xuid = player->getUniqueId().str();
            }
            result.push_back(std::move(info));
        }
    }
#endif
    return result;
}

core::business::ServerStatusInfo EndstoneAdapter::server_status() const {
    core::business::ServerStatusInfo info{};
    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - started_at_);
    info.uptime_seconds = elapsed.count() > 0 ? static_cast<std::uint64_t>(elapsed.count()) : 0U;

#ifdef PUREBE_ENDSTONE_WITH_SDK
    std::lock_guard<std::mutex> lock(plugin_mutex_);
    if (plugin_ != nullptr) {
        const auto& server = plugin_->getServer();
        const auto players = server.getOnlinePlayers();
        info.players.reserve(players.size());
        for (const auto* player : players) {
            if (player == nullptr) {
                continue;
            }
            core::business::PlayerInfo item{};
            item.name = player->getName();
            const std::string xuid = player->getXuid();
            if (!xuid.empty()) {
                item.xuid = xuid;
            } else {
                item.xuid = player->getUniqueId().str();
            }
            info.players.push_back(std::move(item));
        }
        info.online_players = static_cast<std::uint64_t>(info.players.size());
        const int max_players = server.getMaxPlayers();
        info.max_players = max_players > 0 ? static_cast<std::uint64_t>(max_players) : 0U;
        info.tps = static_cast<double>(server.getCurrentTicksPerSecond());
        info.mspt = static_cast<double>(server.getCurrentMillisecondsPerTick());
        return info;
    }
#endif

    info.players = online_players();
    info.online_players = static_cast<std::uint64_t>(info.players.size());
    return info;
}

std::string EndstoneAdapter::sanitize_player_argument(std::string_view player_name) {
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

core::business::CommandResult EndstoneAdapter::whitelist_add(std::string_view player_name) {
    // 基岩版 BDS 原生白名单命令为 allowlist（兼容 whitelist 别名）。
    return execute_command("allowlist add \"" + sanitize_player_argument(player_name) + "\"");
}

core::business::CommandResult EndstoneAdapter::whitelist_remove(std::string_view player_name) {
    return execute_command("allowlist remove \"" + sanitize_player_argument(player_name) + "\"");
}

std::vector<std::string> EndstoneAdapter::whitelist_list() {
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

} // namespace kurobridge::purebe::endstone
