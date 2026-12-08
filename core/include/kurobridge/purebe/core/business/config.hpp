#pragma once

#include "kurobridge/purebe/core/server/ws_server.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::business {

// 配置解析、校验或引导落盘失败时抛出的类型化异常。
class ConfigException : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// 群管理员映射：频道命中且用户 ID 在 users 内时，按 allowed_commands / denied_commands 判定。
struct AdminMapping {
    std::string channel;
    std::vector<std::string> users;
    std::vector<std::string> allowed_commands;
    std::vector<std::string> denied_commands;

    bool operator==(const AdminMapping&) const = default;
};

// 命名权限组：可跨频道或按频道列表授予指定用户命令权限。
struct CommandGroup {
    std::string name;
    std::vector<std::string> channels;
    std::vector<std::string> users;
    std::vector<std::string> allowed_commands;
    std::vector<std::string> denied_commands;

    bool operator==(const CommandGroup&) const = default;
};

// 细粒度命令权限策略（普通群友安全白名单、全局黑名单与命名权限组）。
struct CommandPolicyConfig {
    std::vector<std::string> public_allowed;
    std::vector<std::string> denied;
    std::vector<CommandGroup> groups;

    bool operator==(const CommandPolicyConfig&) const = default;
};

// 转发策略配置：双向独立开关、事件类型开关、关键词/正则过滤与踢出后退服去重窗口。
struct ForwardConfig {
    static constexpr std::array<std::string_view, 12> kSupportedEvents = {
        "chat", "join",      "leave",         "death",  "advancement",  "kick",
        "ban",  "broadcast", "server_switch", "status", "server_start", "server_stop",
    };

    static constexpr std::uint64_t kDefaultKickLeaveDedupWindowMs = 5000;

    bool game_to_platform = true;
    bool platform_to_game = true;
    bool suppress_leave_on_kick = true;
    std::uint64_t kick_leave_dedup_window_ms = kDefaultKickLeaveDedupWindowMs;
    std::map<std::string, bool> events = default_events();
    std::vector<std::string> keywords;
    std::vector<std::string> regexes;

    [[nodiscard]] static std::map<std::string, bool> default_events() {
        std::map<std::string, bool> result;
        for (const auto name : kSupportedEvents) {
            result.emplace(std::string(name), true);
        }
        return result;
    }

    [[nodiscard]] bool is_event_enabled(std::string_view event_type) const {
        const auto it = events.find(std::string(event_type));
        return it == events.end() ? true : it->second;
    }

    bool operator==(const ForwardConfig&) const = default;
};

// 消息展示格式配置（群 -> 服与服 -> 群模板及颜色码转换开关）。
struct FormatConfig {
    static constexpr std::string_view kDefaultPlatformChatFormat = "{prefix}<{sender}> {content}";
    static constexpr std::string_view kDefaultGameChatFormat = "{content}";

    std::string prefix;
    std::string platform_chat_format = std::string(kDefaultPlatformChatFormat);
    std::string game_chat_format = std::string(kDefaultGameChatFormat);
    bool translate_color_codes = true;

    bool operator==(const FormatConfig&) const = default;
};

// 白名单自助绑定与审批流配置。
struct WhitelistConfig {
    static constexpr std::uint32_t kDefaultMaxBindingsPerUser = 1;
    static constexpr std::string_view kDefaultUsernameRegex = "^[A-Za-z0-9_]{3,16}$";

    bool enabled = false;
    bool self_service = false;
    bool require_approval = false;
    std::uint32_t max_bindings_per_user = kDefaultMaxBindingsPerUser;
    std::string username_regex = std::string(kDefaultUsernameRegex);

    bool operator==(const WhitelistConfig&) const = default;
};

// 服务器状态上报与实时查询配置。
struct StatusConfig {
    static constexpr std::uint32_t kDefaultIntervalSeconds = 60;

    std::uint32_t interval_seconds = kDefaultIntervalSeconds;
    bool live_query = true;

    bool operator==(const StatusConfig&) const = default;
};

// PureBE 完整核心配置模型（不含任何 Node / embedded / IPC 段）。
struct PureConfig {
    static constexpr std::string_view kDefaultServerId = "kurobridge-purebe";

    std::string server_id = std::string(kDefaultServerId);
    std::string token;
    server::WsServerConfig ws{};
    std::vector<std::string> channels;
    std::vector<AdminMapping> admins;
    CommandPolicyConfig commands{};
    ForwardConfig forward{};
    FormatConfig format{};
    WhitelistConfig whitelist{};
    StatusConfig status{};
    bool debug = false;
};

} // namespace kurobridge::purebe::core::business
