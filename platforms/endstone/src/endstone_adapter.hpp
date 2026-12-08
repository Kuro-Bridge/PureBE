#pragma once

#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"

#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef PUREBE_ENDSTONE_WITH_SDK
#include <endstone/logger.h>
#include <endstone/plugin/plugin.h>
#include <endstone/server.h>
#endif

namespace kurobridge::purebe::endstone {

// Endstone 平台日志桥接实现。
// 开启 PUREBE_ENDSTONE_WITH_SDK 时转发至 endstone::Logger；无 SDK 时输出至标准流或回调。
class EndstoneLogger final : public core::server::KbLogger {
  public:
    using FallbackSink = std::function<void(core::server::LogLevel, std::string_view)>;

#ifdef PUREBE_ENDSTONE_WITH_SDK
    explicit EndstoneLogger(::endstone::Logger* logger = nullptr) noexcept : logger_(logger) {}
    void set_logger(::endstone::Logger* logger) noexcept {
        logger_ = logger;
    }
#else
    explicit EndstoneLogger(FallbackSink sink = nullptr) : fallback_sink_(std::move(sink)) {}
#endif

    void log(core::server::LogLevel level, std::string_view message) override;

  private:
#ifdef PUREBE_ENDSTONE_WITH_SDK
    ::endstone::Logger* logger_ = nullptr;
#else
    FallbackSink fallback_sink_;
#endif
    std::mutex mutex_;
};

// Endstone 平台能力适配器：完整实现 PlatformAdapter 契约，严禁包含协议与业务规则。
class EndstoneAdapter final : public core::business::PlatformAdapter {
  public:
#ifdef PUREBE_ENDSTONE_WITH_SDK
    explicit EndstoneAdapter(::endstone::Plugin* plugin = nullptr);
    void attach_plugin(::endstone::Plugin* plugin);
    void detach_plugin() noexcept;
#else
    EndstoneAdapter();
#endif

    [[nodiscard]] std::string_view platform_name() const noexcept override;
    void run_on_main_thread(std::function<void()> task) override;
    void broadcast_message(std::string_view message) override;
    [[nodiscard]] core::business::CommandResult execute_command(std::string_view command) override;

    [[nodiscard]] std::string server_version() const override;
    [[nodiscard]] std::vector<core::business::PlayerInfo> online_players() const override;
    [[nodiscard]] core::business::ServerStatusInfo server_status() const override;

    [[nodiscard]] core::business::CommandResult
    whitelist_add(std::string_view player_name) override;
    [[nodiscard]] core::business::CommandResult
    whitelist_remove(std::string_view player_name) override;
    [[nodiscard]] std::vector<std::string> whitelist_list() override;

  private:
    [[nodiscard]] static std::string sanitize_player_argument(std::string_view player_name);

    std::chrono::steady_clock::time_point started_at_;
    std::thread::id main_thread_id_;
#ifdef PUREBE_ENDSTONE_WITH_SDK
    ::endstone::Plugin* plugin_ = nullptr;
    mutable std::mutex plugin_mutex_;
#endif
};

} // namespace kurobridge::purebe::endstone
