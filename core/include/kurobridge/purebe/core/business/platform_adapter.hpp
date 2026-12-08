#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::business {

struct CommandResult {
    bool success = false;
    std::string output;
};

// 在线玩家信息（兼容基岩 XUID 与 UUID）。
struct PlayerInfo {
    std::string name;
    std::optional<std::string> xuid;
};

// 服务端实时状态信息（供 query status / players 与周期状态上报使用）。
struct ServerStatusInfo {
    std::uint64_t online_players = 0;
    std::uint64_t max_players = 0;
    double tps = 20.0;
    std::optional<double> mspt;
    std::uint64_t uptime_seconds = 0;
    std::vector<PlayerInfo> players;
};

// 平台薄壳必须实现的宿主能力契约。
// 所有游戏事件采集、主线程调度、消息广播、命令执行与状态查询均通过该接口与核心解耦。
class PlatformAdapter {
  public:
    virtual ~PlatformAdapter() = default;

    // 返回平台标识（例如 "endstone" / "levilamina"）。
    [[nodiscard]] virtual std::string_view platform_name() const noexcept = 0;

    // 将任务投递至服务端主线程执行。
    virtual void run_on_main_thread(std::function<void()> task) = 0;

    // 向游戏内全体在线玩家广播消息。
    virtual void broadcast_message(std::string_view message) = 0;

    // 在服务端控制台上下文中执行命令并返回输出。
    [[nodiscard]] virtual CommandResult execute_command(std::string_view command) = 0;

    // 返回 BE 服务端或插件版本字符串（供 hello_ack.version 使用）。
    [[nodiscard]] virtual std::string server_version() const {
        return "0.1.0";
    }

    // 返回当前在线玩家列表（名称及可选 XUID/UUID）。
    [[nodiscard]] virtual std::vector<PlayerInfo> online_players() const {
        return {};
    }

    // 返回当前服务端状态快照（默认根据 online_players() 组装，平台薄壳可覆写补充
    // TPS/MSPT/上限等）。
    [[nodiscard]] virtual ServerStatusInfo server_status() const {
        ServerStatusInfo info{};
        info.players = online_players();
        info.online_players = static_cast<std::uint64_t>(info.players.size());
        return info;
    }

    // 白名单添加操作（默认通过命令网关执行，平台薄壳可覆写直接调用原生接口）。
    [[nodiscard]] virtual CommandResult whitelist_add(std::string_view player_name) {
        return execute_command("whitelist add " + std::string(player_name));
    }

    // 白名单移除操作（默认通过命令网关执行，平台薄壳可覆写直接调用原生接口）。
    [[nodiscard]] virtual CommandResult whitelist_remove(std::string_view player_name) {
        return execute_command("whitelist remove " + std::string(player_name));
    }

    // 白名单列表查询（默认通过命令网关执行并按行拆分输出）。
    [[nodiscard]] virtual std::vector<std::string> whitelist_list() {
        const auto result = execute_command("whitelist list");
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
};

} // namespace kurobridge::purebe::core::business
