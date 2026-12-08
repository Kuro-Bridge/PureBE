#pragma once

#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"

#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#ifdef PUREBE_LEVILAMINA_WITH_SDK
#include <ll/api/io/Logger.h>
#include <ll/api/mod/NativeMod.h>
#endif

namespace kurobridge::purebe::levilamina {

// LeviLamina 原生日志桥接实现（零 LSE / QuickJS / Node.js 依赖）。
class LeviLaminaLogger final : public core::server::KbLogger {
  public:
    using FallbackSink = std::function<void(core::server::LogLevel, std::string_view)>;

#ifdef PUREBE_LEVILAMINA_WITH_SDK
    explicit LeviLaminaLogger(ll::io::Logger* logger = nullptr) noexcept : logger_(logger) {}
    void set_logger(ll::io::Logger* logger) noexcept {
        logger_ = logger;
    }
#else
    explicit LeviLaminaLogger(FallbackSink sink = nullptr) : fallback_sink_(std::move(sink)) {}
#endif

    void log(core::server::LogLevel level, std::string_view message) override;

  private:
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    ll::io::Logger* logger_ = nullptr;
#else
    FallbackSink fallback_sink_;
#endif
    std::mutex mutex_;
};

// LeviLamina 原生 C++ Mod 平台能力适配器：完整实现 PlatformAdapter 契约。
class LeviLaminaAdapter final : public core::business::PlatformAdapter {
  public:
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    explicit LeviLaminaAdapter(ll::mod::NativeMod* mod = nullptr);
    void attach_mod(ll::mod::NativeMod* mod);
    void detach_mod() noexcept;
#else
    LeviLaminaAdapter();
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
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    ll::mod::NativeMod* mod_ = nullptr;
    mutable std::mutex mod_mutex_;
#endif
};

} // namespace kurobridge::purebe::levilamina
