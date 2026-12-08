#pragma once

#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace kurobridge::purebe::standalone {

// 独立验证宿主日志器：线程安全、UTF-8 实时无缓冲刷出至 stdout/stderr。
class StandaloneLogger final : public core::server::KbLogger {
  public:
    explicit StandaloneLogger(bool debug_enabled = false) noexcept
        : debug_enabled_(debug_enabled) {}

    void set_debug_enabled(bool enabled) noexcept {
        debug_enabled_.store(enabled, std::memory_order_relaxed);
    }

    [[nodiscard]] bool debug_enabled() const noexcept {
        return debug_enabled_.load(std::memory_order_relaxed);
    }

    void log(core::server::LogLevel level, std::string_view message) override;

  private:
    std::atomic<bool> debug_enabled_{false};
    std::mutex output_mutex_;
};

// 内存态模拟基岩版宿主适配器：维护在线玩家集合、白名单集合与主线程任务队列。
// 零外部 SDK 依赖，可直接用于本地联调、冒烟验证与单元测试。
class StandaloneAdapter final : public core::business::PlatformAdapter {
  public:
    using BroadcastObserver = std::function<void(std::string_view)>;

    explicit StandaloneAdapter(std::uint64_t max_players = 20,
                               BroadcastObserver broadcast_observer = nullptr);
    ~StandaloneAdapter() override;

    StandaloneAdapter(const StandaloneAdapter&) = delete;
    StandaloneAdapter& operator=(const StandaloneAdapter&) = delete;

    // 启动/停止后台主线程任务泵（用于独立宿主实时消费来自 WS 线程的投递任务）。
    void start_main_thread_pump();
    void stop_main_thread_pump();

    // 手动排空当前主线程任务队列并返回执行的任务数（便于单元测试确定性验证）。
    std::size_t drain_main_thread_tasks();
    [[nodiscard]] std::size_t pending_main_thread_tasks() const;

    // 在线玩家状态变更（返回模拟 XUID）。
    std::string player_join(std::string_view player_name,
                            std::optional<std::string> xuid = std::nullopt);
    std::optional<std::string> player_leave(std::string_view player_name);
    [[nodiscard]] std::optional<std::string> find_player_xuid(std::string_view player_name) const;
    [[nodiscard]] bool is_player_online(std::string_view player_name) const;

    // 查看广播历史记录（供单测断言）。
    [[nodiscard]] std::vector<std::string> broadcast_history() const;

    // ---- PlatformAdapter 契约实现 ----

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
    [[nodiscard]] static std::string make_synthetic_xuid(std::string_view player_name);
    [[nodiscard]] static std::string trim_copy(std::string_view input);

    std::chrono::steady_clock::time_point started_at_;
    std::uint64_t max_players_ = 20;
    BroadcastObserver broadcast_observer_;

    mutable std::mutex state_mutex_;
    std::map<std::string, std::string> online_players_;
    std::set<std::string> whitelist_;
    std::vector<std::string> broadcasts_;

    mutable std::mutex queue_mutex_;
    std::condition_variable queue_cv_;
    std::queue<std::function<void()>> main_thread_queue_;
    bool pump_running_ = false;
    std::thread pump_thread_;
};

} // namespace kurobridge::purebe::standalone
