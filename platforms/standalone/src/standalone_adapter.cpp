#include "standalone_adapter.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <utility>

namespace kurobridge::purebe::standalone {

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

std::string to_lower_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string strip_quotes(std::string_view text) {
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        return std::string(text.substr(1, text.size() - 2));
    }
    return std::string(text);
}

} // namespace

void StandaloneLogger::log(core::server::LogLevel level, std::string_view message) {
    if (level == core::server::LogLevel::Debug && !debug_enabled()) {
        return;
    }

    std::lock_guard<std::mutex> lock(output_mutex_);
    auto& stream = (level == core::server::LogLevel::Warn || level == core::server::LogLevel::Error)
                       ? std::cerr
                       : std::cout;
    stream << "[PureBE][" << level_tag(level) << "] " << message << '\n' << std::flush;
}

StandaloneAdapter::StandaloneAdapter(std::uint64_t max_players,
                                     BroadcastObserver broadcast_observer)
    : started_at_(std::chrono::steady_clock::now()), max_players_(max_players),
      broadcast_observer_(std::move(broadcast_observer)) {}

StandaloneAdapter::~StandaloneAdapter() {
    stop_main_thread_pump();
}

void StandaloneAdapter::start_main_thread_pump() {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    if (pump_running_) {
        return;
    }
    pump_running_ = true;
    pump_thread_ = std::thread([this]() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> ulock(queue_mutex_);
                queue_cv_.wait(ulock,
                               [this]() { return !pump_running_ || !main_thread_queue_.empty(); });
                if (!pump_running_ && main_thread_queue_.empty()) {
                    break;
                }
                task = std::move(main_thread_queue_.front());
                main_thread_queue_.pop();
            }
            if (task) {
                task();
            }
        }
    });
}

void StandaloneAdapter::stop_main_thread_pump() {
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (!pump_running_) {
            return;
        }
        pump_running_ = false;
    }
    queue_cv_.notify_all();
    if (pump_thread_.joinable()) {
        pump_thread_.join();
    }
}

std::size_t StandaloneAdapter::drain_main_thread_tasks() {
    std::size_t executed = 0U;
    for (;;) {
        std::function<void()> task;
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            if (main_thread_queue_.empty()) {
                break;
            }
            task = std::move(main_thread_queue_.front());
            main_thread_queue_.pop();
        }
        if (task) {
            task();
            ++executed;
        }
    }
    return executed;
}

std::size_t StandaloneAdapter::pending_main_thread_tasks() const {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    return main_thread_queue_.size();
}

std::string StandaloneAdapter::make_synthetic_xuid(std::string_view player_name) {
    const std::size_t hashed = std::hash<std::string_view>{}(player_name);
    std::ostringstream oss;
    oss << "2535" << std::setw(12) << std::setfill('0') << (hashed % 1000000000000ULL);
    return oss.str();
}

std::string StandaloneAdapter::trim_copy(std::string_view input) {
    std::size_t begin = 0U;
    while (begin < input.size() && std::isspace(static_cast<unsigned char>(input[begin])) != 0) {
        ++begin;
    }
    std::size_t end = input.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1])) != 0) {
        --end;
    }
    return std::string(input.substr(begin, end - begin));
}

std::string StandaloneAdapter::player_join(std::string_view player_name,
                                           std::optional<std::string> xuid) {
    const std::string name = trim_copy(player_name);
    const std::string resolved_xuid =
        (xuid.has_value() && !xuid->empty()) ? *xuid : make_synthetic_xuid(name);
    std::lock_guard<std::mutex> lock(state_mutex_);
    online_players_[name] = resolved_xuid;
    return resolved_xuid;
}

std::optional<std::string> StandaloneAdapter::player_leave(std::string_view player_name) {
    const std::string name = trim_copy(player_name);
    std::lock_guard<std::mutex> lock(state_mutex_);
    const auto it = online_players_.find(name);
    if (it == online_players_.end()) {
        return std::nullopt;
    }
    std::string xuid = it->second;
    online_players_.erase(it);
    return xuid;
}

std::optional<std::string> StandaloneAdapter::find_player_xuid(std::string_view player_name) const {
    const std::string name = trim_copy(player_name);
    std::lock_guard<std::mutex> lock(state_mutex_);
    const auto it = online_players_.find(name);
    if (it == online_players_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool StandaloneAdapter::is_player_online(std::string_view player_name) const {
    const std::string name = trim_copy(player_name);
    std::lock_guard<std::mutex> lock(state_mutex_);
    return online_players_.find(name) != online_players_.end();
}

std::vector<std::string> StandaloneAdapter::broadcast_history() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return broadcasts_;
}

std::string_view StandaloneAdapter::platform_name() const noexcept {
    return "standalone";
}

void StandaloneAdapter::run_on_main_thread(std::function<void()> task) {
    if (!task) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        main_thread_queue_.push(std::move(task));
    }
    queue_cv_.notify_one();
}

void StandaloneAdapter::broadcast_message(std::string_view message) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        broadcasts_.emplace_back(message);
    }
    if (broadcast_observer_) {
        broadcast_observer_(message);
    }
}

core::business::CommandResult StandaloneAdapter::execute_command(std::string_view command) {
    const std::string trimmed = trim_copy(command);
    if (trimmed.empty()) {
        return core::business::CommandResult{false, "空命令"};
    }

    // 兼容可选的前导斜杠。
    const std::string_view body =
        trimmed.front() == '/' ? std::string_view(trimmed).substr(1) : std::string_view(trimmed);

    const std::size_t first_space = body.find(' ');
    const std::string verb =
        to_lower_ascii(first_space == std::string_view::npos ? body : body.substr(0, first_space));
    const std::string rest = first_space == std::string_view::npos
                                 ? std::string{}
                                 : trim_copy(body.substr(first_space + 1));

    if (verb == "list") {
        const auto players = online_players();
        std::ostringstream oss;
        oss << "There are " << players.size() << "/" << max_players_ << " players online:";
        if (!players.empty()) {
            oss << ' ';
            for (std::size_t i = 0; i < players.size(); ++i) {
                if (i > 0) {
                    oss << ", ";
                }
                oss << players[i].name;
            }
        }
        return core::business::CommandResult{true, oss.str()};
    }

    if (verb == "say") {
        if (rest.empty()) {
            return core::business::CommandResult{false, "用法: say <message>"};
        }
        const std::string line = "[Server] " + rest;
        broadcast_message(line);
        return core::business::CommandResult{true, line};
    }

    if (verb == "whitelist" || verb == "allowlist") {
        const std::size_t sub_space = rest.find(' ');
        const std::string sub = to_lower_ascii(sub_space == std::string::npos
                                                   ? std::string_view(rest)
                                                   : std::string_view(rest).substr(0, sub_space));
        const std::string arg = sub_space == std::string::npos
                                    ? std::string{}
                                    : strip_quotes(trim_copy(rest.substr(sub_space + 1)));

        if (sub == "add") {
            return whitelist_add(arg);
        }
        if (sub == "remove") {
            return whitelist_remove(arg);
        }
        if (sub == "list") {
            const auto entries = whitelist_list();
            if (entries.empty()) {
                return core::business::CommandResult{true, ""};
            }
            std::ostringstream oss;
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (i > 0) {
                    oss << '\n';
                }
                oss << entries[i];
            }
            return core::business::CommandResult{true, oss.str()};
        }
        return core::business::CommandResult{false, "用法: whitelist <add|remove|list> [player]"};
    }

    return core::business::CommandResult{false, "未知命令: " + std::string(body)};
}

std::string StandaloneAdapter::server_version() const {
    return "PureBE-Standalone 0.1.0";
}

std::vector<core::business::PlayerInfo> StandaloneAdapter::online_players() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    std::vector<core::business::PlayerInfo> players;
    players.reserve(online_players_.size());
    for (const auto& [name, xuid] : online_players_) {
        players.push_back(core::business::PlayerInfo{
            .name = name,
            .xuid = xuid,
        });
    }
    return players;
}

core::business::ServerStatusInfo StandaloneAdapter::server_status() const {
    core::business::ServerStatusInfo info{};
    info.players = online_players();
    info.online_players = static_cast<std::uint64_t>(info.players.size());
    info.max_players = max_players_;
    info.tps = 20.0;
    info.mspt = 5.0;
    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - started_at_);
    info.uptime_seconds = elapsed.count() > 0 ? static_cast<std::uint64_t>(elapsed.count()) : 0U;
    return info;
}

core::business::CommandResult StandaloneAdapter::whitelist_add(std::string_view player_name) {
    const std::string name = strip_quotes(trim_copy(player_name));
    if (name.empty()) {
        return core::business::CommandResult{false, "玩家名称不能为空"};
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    const auto [_, inserted] = whitelist_.insert(name);
    if (!inserted) {
        return core::business::CommandResult{true, "玩家已在白名单中: " + name};
    }
    return core::business::CommandResult{true, "已添加至白名单: " + name};
}

core::business::CommandResult StandaloneAdapter::whitelist_remove(std::string_view player_name) {
    const std::string name = strip_quotes(trim_copy(player_name));
    if (name.empty()) {
        return core::business::CommandResult{false, "玩家名称不能为空"};
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    const std::size_t erased = whitelist_.erase(name);
    if (erased == 0U) {
        return core::business::CommandResult{false, "白名单中不存在玩家: " + name};
    }
    return core::business::CommandResult{true, "已从白名单移除: " + name};
}

std::vector<std::string> StandaloneAdapter::whitelist_list() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return std::vector<std::string>(whitelist_.begin(), whitelist_.end());
}

} // namespace kurobridge::purebe::standalone
