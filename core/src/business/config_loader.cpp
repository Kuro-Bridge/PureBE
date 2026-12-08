#include "kurobridge/purebe/core/business/config_loader.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::business {

namespace {

constexpr std::size_t kMinMaxFrameSize = 1024U;

const nlohmann::json* find_field(const nlohmann::json& obj, std::string_view primary,
                                 std::string_view alias = {}) {
    if (const auto it = obj.find(std::string(primary)); it != obj.end()) {
        return &(*it);
    }
    if (!alias.empty()) {
        if (const auto it = obj.find(std::string(alias)); it != obj.end()) {
            return &(*it);
        }
    }
    return nullptr;
}

bool parse_optional_bool(const nlohmann::json* node, std::string_view field, bool default_value) {
    if (node == nullptr || node->is_null()) {
        return default_value;
    }
    if (!node->is_boolean()) {
        throw ConfigException(std::string(field) + " 必须是布尔值");
    }
    return node->get<bool>();
}

std::int64_t parse_integral_number(const nlohmann::json& node, std::string_view field) {
    if (node.is_number_integer()) {
        return node.get<std::int64_t>();
    }
    if (node.is_number_unsigned()) {
        const auto val = node.get<std::uint64_t>();
        if (val > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            throw ConfigException(std::string(field) + " 超出整数范围");
        }
        return static_cast<std::int64_t>(val);
    }
    if (node.is_number_float()) {
        const double val = node.get<double>();
        if (!std::isfinite(val) || std::trunc(val) != val) {
            throw ConfigException(std::string(field) + " 必须是整数");
        }
        if (val < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
            val > static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
            throw ConfigException(std::string(field) + " 超出整数范围");
        }
        return static_cast<std::int64_t>(val);
    }
    throw ConfigException(std::string(field) + " 必须是整数");
}

std::uint64_t
parse_optional_uint64(const nlohmann::json* node, std::string_view field,
                      std::uint64_t default_value, std::uint64_t min_value,
                      std::uint64_t max_value = std::numeric_limits<std::uint64_t>::max()) {
    if (node == nullptr || node->is_null()) {
        return default_value;
    }
    const std::int64_t val = parse_integral_number(*node, field);
    if (val < 0 || static_cast<std::uint64_t>(val) < min_value ||
        static_cast<std::uint64_t>(val) > max_value) {
        throw ConfigException(std::string(field) + " 必须在 [" + std::to_string(min_value) + ", " +
                              std::to_string(max_value) + "] 范围内");
    }
    return static_cast<std::uint64_t>(val);
}

std::vector<std::string> parse_non_empty_string_array(const nlohmann::json* node,
                                                      std::string_view field, bool required) {
    if (node == nullptr || node->is_null()) {
        if (required) {
            throw ConfigException(std::string(field) + " 必须是字符串数组（必填，可空）");
        }
        return {};
    }
    if (!node->is_array()) {
        throw ConfigException(std::string(field) + " 必须是字符串数组");
    }
    std::vector<std::string> values;
    values.reserve(node->size());
    for (const auto& elem : *node) {
        if (!elem.is_string()) {
            throw ConfigException(std::string(field) + " 的元素必须是非空字符串");
        }
        const auto text = elem.get<std::string>();
        if (text.empty()) {
            throw ConfigException(std::string(field) + " 的元素必须是非空字符串");
        }
        if (std::find(values.begin(), values.end(), text) == values.end()) {
            values.push_back(text);
        }
    }
    return values;
}

void validate_regex(std::string_view expr, std::string_view field) {
    try {
        const std::regex compiled(expr.begin(), expr.end(), std::regex::ECMAScript);
        (void)compiled;
    } catch (const std::regex_error& ex) {
        throw ConfigException(std::string(field) + " 包含非法正则表达式：" + std::string(expr) +
                              "（" + ex.what() + "）");
    }
}

std::vector<std::string> parse_command_rules(const nlohmann::json* node, std::string_view field) {
    auto rules = parse_non_empty_string_array(node, field, false);
    for (const auto& rule : rules) {
        constexpr std::string_view kRegexPrefix = "regex:";
        if (rule.size() >= kRegexPrefix.size() &&
            std::string_view(rule).substr(0, kRegexPrefix.size()) == kRegexPrefix) {
            const std::string_view expr = std::string_view(rule).substr(kRegexPrefix.size());
            if (expr.empty()) {
                throw ConfigException(std::string(field) + " 包含空的正则表达式规则：" + rule);
            }
            validate_regex(expr, field);
        }
    }
    return rules;
}

std::string parse_server_id(const nlohmann::json& root) {
    if (const auto* server_node = find_field(root, "server");
        server_node != nullptr && !server_node->is_null()) {
        if (!server_node->is_object()) {
            throw ConfigException("server 必须是对象");
        }
        if (const auto* id_node = find_field(*server_node, "id");
            id_node != nullptr && !id_node->is_null()) {
            if (!id_node->is_string() || id_node->get<std::string>().empty()) {
                throw ConfigException("server.id 必须是非空字符串");
            }
            return id_node->get<std::string>();
        }
    }
    if (const auto* top_id = find_field(root, "server_id", "serverId");
        top_id != nullptr && !top_id->is_null()) {
        if (!top_id->is_string() || top_id->get<std::string>().empty()) {
            throw ConfigException("server_id 必须是非空字符串");
        }
        return top_id->get<std::string>();
    }
    return std::string(PureConfig::kDefaultServerId);
}

server::WsServerConfig parse_ws(const nlohmann::json* node) {
    server::WsServerConfig ws{};
    ws.host = "127.0.0.1";
    ws.port = 25580;
    ws.path = "/kurobridge";

    if (node == nullptr || node->is_null()) {
        return ws;
    }
    if (!node->is_object()) {
        throw ConfigException("ws 必须是对象");
    }

    if (const auto* host_node = find_field(*node, "host");
        host_node != nullptr && !host_node->is_null()) {
        if (!host_node->is_string() || host_node->get<std::string>().empty()) {
            throw ConfigException("ws.host 必须是非空字符串");
        }
        ws.host = host_node->get<std::string>();
    }

    if (const auto* port_node = find_field(*node, "port");
        port_node != nullptr && !port_node->is_null()) {
        const auto port = parse_optional_uint64(port_node, "ws.port", ws.port, 0U, 65535U);
        ws.port = static_cast<std::uint16_t>(port);
    }

    if (const auto* path_node = find_field(*node, "path");
        path_node != nullptr && !path_node->is_null()) {
        if (!path_node->is_string()) {
            throw ConfigException("ws.path 必须是非空字符串");
        }
        const auto path = path_node->get<std::string>();
        if (path.empty() || path.front() != '/') {
            throw ConfigException("ws.path 必须是以 '/' 开头的非空字符串");
        }
        ws.path = path;
    }

    ws.max_frame_size = static_cast<std::size_t>(parse_optional_uint64(
        find_field(*node, "maxFrameSize", "max_frame_size"), "ws.maxFrameSize", ws.max_frame_size,
        kMinMaxFrameSize, static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())));

    ws.session.hello_timeout_ms =
        parse_optional_uint64(find_field(*node, "helloTimeoutMs", "hello_timeout_ms"),
                              "ws.helloTimeoutMs", ws.session.hello_timeout_ms, 0U);

    ws.session.idle_timeout_ms =
        parse_optional_uint64(find_field(*node, "idleTimeoutMs", "idle_timeout_ms"),
                              "ws.idleTimeoutMs", ws.session.idle_timeout_ms, 0U);

    ws.session.command_chunk_threshold = static_cast<std::size_t>(
        parse_optional_uint64(find_field(*node, "commandChunkThreshold", "command_chunk_threshold"),
                              "ws.commandChunkThreshold", ws.session.command_chunk_threshold, 0U,
                              static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())));

    if (const auto* tls_node = find_field(*node, "tls");
        tls_node != nullptr && !tls_node->is_null()) {
        if (!tls_node->is_object()) {
            throw ConfigException("ws.tls 必须是对象");
        }
        ws.tls_enabled =
            parse_optional_bool(find_field(*tls_node, "enabled"), "ws.tls.enabled", false);
    }

    return ws;
}

std::vector<AdminMapping> parse_admins_array(const nlohmann::json* node, std::string_view field) {
    if (node == nullptr || node->is_null()) {
        return {};
    }
    if (!node->is_array()) {
        throw ConfigException(std::string(field) + " 必须是 {channel, users} 对象数组");
    }

    std::vector<AdminMapping> result;
    std::vector<std::string> seen_channels;
    for (const auto& elem : *node) {
        if (!elem.is_object()) {
            throw ConfigException(std::string(field) + " 的条目必须是对象");
        }
        const auto* ch_node = find_field(elem, "channel");
        if (ch_node == nullptr || !ch_node->is_string() || ch_node->get<std::string>().empty()) {
            throw ConfigException(std::string(field) + "[].channel 必须是非空字符串");
        }
        const auto channel = ch_node->get<std::string>();
        auto users = parse_non_empty_string_array(find_field(elem, "users"),
                                                  std::string(field) + "[].users", true);
        auto allowed = parse_command_rules(find_field(elem, "allowedCommands", "allowed_commands"),
                                           std::string(field) + "[].allowedCommands");
        auto denied = parse_command_rules(find_field(elem, "deniedCommands", "denied_commands"),
                                          std::string(field) + "[].deniedCommands");

        // 频道重复时保留首个（对齐 PureJE）。
        if (std::find(seen_channels.begin(), seen_channels.end(), channel) == seen_channels.end()) {
            seen_channels.push_back(channel);
            result.push_back(AdminMapping{
                .channel = channel,
                .users = std::move(users),
                .allowed_commands = std::move(allowed),
                .denied_commands = std::move(denied),
            });
        }
    }
    return result;
}

std::vector<CommandGroup> parse_command_groups(const nlohmann::json* node, std::string_view field) {
    if (node == nullptr || node->is_null()) {
        return {};
    }
    if (!node->is_array()) {
        throw ConfigException(std::string(field) + " 必须是权限组对象数组");
    }

    std::vector<CommandGroup> groups;
    groups.reserve(node->size());
    for (const auto& elem : *node) {
        if (!elem.is_object()) {
            throw ConfigException(std::string(field) + " 的条目必须是对象");
        }
        const auto* name_node = find_field(elem, "name");
        if (name_node == nullptr || !name_node->is_string() ||
            name_node->get<std::string>().empty()) {
            throw ConfigException(std::string(field) + "[].name 必须是非空字符串");
        }
        auto channels = parse_non_empty_string_array(find_field(elem, "channels"),
                                                     std::string(field) + "[].channels", false);
        auto users = parse_non_empty_string_array(find_field(elem, "users"),
                                                  std::string(field) + "[].users", true);
        auto allowed = parse_command_rules(find_field(elem, "allowedCommands", "allowed_commands"),
                                           std::string(field) + "[].allowedCommands");
        auto denied = parse_command_rules(find_field(elem, "deniedCommands", "denied_commands"),
                                          std::string(field) + "[].deniedCommands");

        groups.push_back(CommandGroup{
            .name = name_node->get<std::string>(),
            .channels = std::move(channels),
            .users = std::move(users),
            .allowed_commands = std::move(allowed),
            .denied_commands = std::move(denied),
        });
    }
    return groups;
}

CommandPolicyConfig parse_commands(const nlohmann::json* node, std::string_view field) {
    CommandPolicyConfig policy{};
    if (node == nullptr || node->is_null()) {
        return policy;
    }
    if (!node->is_object()) {
        throw ConfigException(std::string(field) + " 必须是对象");
    }
    policy.public_allowed =
        parse_command_rules(find_field(*node, "publicAllowed", "public_allowed"),
                            std::string(field) + ".publicAllowed");
    policy.denied =
        parse_command_rules(find_field(*node, "denied"), std::string(field) + ".denied");
    policy.groups =
        parse_command_groups(find_field(*node, "groups"), std::string(field) + ".groups");
    return policy;
}

ForwardConfig parse_forward(const nlohmann::json* node) {
    ForwardConfig forward{};
    if (node == nullptr || node->is_null()) {
        return forward;
    }
    if (!node->is_object()) {
        throw ConfigException("forward 必须是对象");
    }

    forward.game_to_platform = parse_optional_bool(
        find_field(*node, "gameToPlatform", "game_to_platform"), "forward.gameToPlatform", true);
    forward.platform_to_game = parse_optional_bool(
        find_field(*node, "platformToGame", "platform_to_game"), "forward.platformToGame", true);
    forward.suppress_leave_on_kick =
        parse_optional_bool(find_field(*node, "suppressLeaveOnKick", "suppress_leave_on_kick"),
                            "forward.suppressLeaveOnKick", true);
    forward.kick_leave_dedup_window_ms = parse_optional_uint64(
        find_field(*node, "kickLeaveDedupWindowMs", "kick_leave_dedup_window_ms"),
        "forward.kickLeaveDedupWindowMs", ForwardConfig::kDefaultKickLeaveDedupWindowMs, 0U);

    if (const auto* events_node = find_field(*node, "events");
        events_node != nullptr && !events_node->is_null()) {
        if (!events_node->is_object()) {
            throw ConfigException("forward.events 必须是对象");
        }
        for (const auto event_name : ForwardConfig::kSupportedEvents) {
            if (const auto* flag = find_field(*events_node, event_name);
                flag != nullptr && !flag->is_null()) {
                forward.events[std::string(event_name)] = parse_optional_bool(
                    flag, std::string("forward.events.") + std::string(event_name), true);
            }
        }
    }

    if (const auto* filter_node = find_field(*node, "filter");
        filter_node != nullptr && !filter_node->is_null()) {
        if (!filter_node->is_object()) {
            throw ConfigException("forward.filter 必须是对象");
        }
        forward.keywords = parse_non_empty_string_array(find_field(*filter_node, "keywords"),
                                                        "forward.filter.keywords", false);
        forward.regexes = parse_non_empty_string_array(find_field(*filter_node, "regexes"),
                                                       "forward.filter.regexes", false);
        for (const auto& re : forward.regexes) {
            validate_regex(re, "forward.filter.regexes");
        }
    }

    return forward;
}

FormatConfig parse_format(const nlohmann::json& root) {
    FormatConfig fmt{};
    const auto* node = find_field(root, "display", "format");
    if (node == nullptr || node->is_null()) {
        return fmt;
    }
    if (!node->is_object()) {
        throw ConfigException("display/format 必须是对象");
    }

    if (const auto* prefix_node = find_field(*node, "prefix");
        prefix_node != nullptr && !prefix_node->is_null()) {
        if (!prefix_node->is_string()) {
            throw ConfigException("display.prefix 必须是字符串");
        }
        fmt.prefix = prefix_node->get<std::string>();
    }

    if (const auto* p2g_node = find_field(*node, "platformChatFormat", "platform_chat_format");
        p2g_node != nullptr && !p2g_node->is_null()) {
        if (!p2g_node->is_string() || p2g_node->get<std::string>().empty()) {
            throw ConfigException("display.platformChatFormat 必须是非空字符串");
        }
        fmt.platform_chat_format = p2g_node->get<std::string>();
    }

    if (const auto* g2p_node = find_field(*node, "gameChatFormat", "game_chat_format");
        g2p_node != nullptr && !g2p_node->is_null()) {
        if (!g2p_node->is_string() || g2p_node->get<std::string>().empty()) {
            throw ConfigException("display.gameChatFormat 必须是非空字符串");
        }
        fmt.game_chat_format = g2p_node->get<std::string>();
    }

    fmt.translate_color_codes =
        parse_optional_bool(find_field(*node, "translateColorCodes", "translate_color_codes"),
                            "display.translateColorCodes", true);

    return fmt;
}

WhitelistConfig parse_whitelist(const nlohmann::json* node) {
    WhitelistConfig wl{};
    if (node == nullptr || node->is_null()) {
        return wl;
    }
    if (!node->is_object()) {
        throw ConfigException("whitelist 必须是对象");
    }

    const auto* enabled_node = find_field(*node, "enabled");
    const auto* self_service_node = find_field(*node, "selfService", "self_service");

    wl.self_service = parse_optional_bool(self_service_node, "whitelist.selfService", false);
    if (enabled_node != nullptr && !enabled_node->is_null()) {
        wl.enabled = parse_optional_bool(enabled_node, "whitelist.enabled", false);
    } else {
        wl.enabled = wl.self_service;
    }

    wl.require_approval =
        parse_optional_bool(find_field(*node, "requireApproval", "require_approval"),
                            "whitelist.requireApproval", false);
    wl.max_bindings_per_user = static_cast<std::uint32_t>(parse_optional_uint64(
        find_field(*node, "maxBindingsPerUser", "max_bindings_per_user"),
        "whitelist.maxBindingsPerUser", WhitelistConfig::kDefaultMaxBindingsPerUser, 0U,
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())));

    if (const auto* regex_node = find_field(*node, "usernameRegex", "username_regex");
        regex_node != nullptr && !regex_node->is_null()) {
        if (!regex_node->is_string() || regex_node->get<std::string>().empty()) {
            throw ConfigException("whitelist.usernameRegex 必须是非空字符串");
        }
        const auto expr = regex_node->get<std::string>();
        validate_regex(expr, "whitelist.usernameRegex");
        wl.username_regex = expr;
    }

    return wl;
}

StatusConfig parse_status(const nlohmann::json* node) {
    StatusConfig st{};
    if (node == nullptr || node->is_null()) {
        return st;
    }
    if (!node->is_object()) {
        throw ConfigException("status 必须是对象");
    }

    st.interval_seconds = static_cast<std::uint32_t>(parse_optional_uint64(
        find_field(*node, "intervalSeconds", "interval_seconds"), "status.intervalSeconds",
        StatusConfig::kDefaultIntervalSeconds, 0U,
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())));
    st.live_query =
        parse_optional_bool(find_field(*node, "liveQuery", "live_query"), "status.liveQuery", true);

    return st;
}

std::string strip_comments(std::string_view input) {
    std::string out;
    out.reserve(input.size());

    bool in_string = false;
    bool escaped = false;
    std::size_t i = 0;
    const std::size_t n = input.size();

    while (i < n) {
        const char ch = input[i];
        if (in_string) {
            out.push_back(ch);
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            ++i;
            continue;
        }

        if (ch == '"') {
            in_string = true;
            out.push_back(ch);
            ++i;
            continue;
        }

        if (ch == '/' && i + 1U < n) {
            const char next = input[i + 1U];
            if (next == '/') {
                i += 2U;
                while (i < n && input[i] != '\n' && input[i] != '\r') {
                    ++i;
                }
                continue;
            }
            if (next == '*') {
                i += 2U;
                bool closed = false;
                while (i + 1U < n) {
                    if (input[i] == '*' && input[i + 1U] == '/') {
                        i += 2U;
                        closed = true;
                        break;
                    }
                    if (input[i] == '\n') {
                        out.push_back('\n');
                    }
                    ++i;
                }
                if (!closed) {
                    throw ConfigException("JSONC 存在未闭合的块注释 /*");
                }
                continue;
            }
        }

        out.push_back(ch);
        ++i;
    }

    return out;
}

std::string strip_trailing_commas(std::string_view input) {
    std::string out;
    out.reserve(input.size());

    bool in_string = false;
    bool escaped = false;
    const std::size_t n = input.size();

    for (std::size_t i = 0; i < n; ++i) {
        const char ch = input[i];
        if (in_string) {
            out.push_back(ch);
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }

        if (ch == '"') {
            in_string = true;
            out.push_back(ch);
            continue;
        }

        if (ch == ',') {
            std::size_t j = i + 1U;
            while (j < n &&
                   (input[j] == ' ' || input[j] == '\t' || input[j] == '\n' || input[j] == '\r')) {
                ++j;
            }
            if (j < n && (input[j] == '}' || input[j] == ']')) {
                // 跳过尾逗号。
                continue;
            }
        }

        out.push_back(ch);
    }

    return out;
}

} // namespace

std::string ConfigLoader::strip_jsonc(std::string_view input) {
    // 剥离可选 UTF-8 BOM。
    if (input.size() >= 3U && static_cast<unsigned char>(input[0]) == 0xEFU &&
        static_cast<unsigned char>(input[1]) == 0xBBU &&
        static_cast<unsigned char>(input[2]) == 0xBFU) {
        input.remove_prefix(3U);
    }
    const std::string without_comments = strip_comments(input);
    return strip_trailing_commas(without_comments);
}

PureConfig ConfigLoader::parse(std::string_view jsonc_text) {
    const std::string clean_json = strip_jsonc(jsonc_text);
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(clean_json);
    } catch (const nlohmann::json::parse_error& ex) {
        throw ConfigException(std::string("配置文件 JSONC 解析失败：") + ex.what());
    }
    return parse_json(root);
}

PureConfig ConfigLoader::parse_json(const nlohmann::json& root) {
    if (!root.is_object()) {
        throw ConfigException("配置根节点必须是 JSON 对象");
    }

    PureConfig config{};
    config.channels = parse_non_empty_string_array(find_field(root, "channels"), "channels", true);

    if (const auto* token_node = find_field(root, "token");
        token_node != nullptr && !token_node->is_null()) {
        if (!token_node->is_string()) {
            throw ConfigException("token 必须是字符串");
        }
        config.token = token_node->get<std::string>();
    }

    config.server_id = parse_server_id(root);
    config.ws = parse_ws(find_field(root, "ws"));
    config.ws.session.server_id = config.server_id;
    config.ws.session.token = config.token;

    // 支持 PureJE 标准的 admins + commands，也兼容合并写法 admin 对象。
    config.admins = parse_admins_array(find_field(root, "admins"), "admins");
    config.commands = parse_commands(find_field(root, "commands"), "commands");

    if (const auto* admin_node = find_field(root, "admin");
        admin_node != nullptr && !admin_node->is_null()) {
        if (!admin_node->is_object()) {
            throw ConfigException("admin 必须是对象");
        }
        if (config.admins.empty()) {
            config.admins =
                parse_admins_array(find_field(*admin_node, "channels", "admins"), "admin.channels");
        }
        const auto merged = parse_commands(admin_node, "admin");
        if (config.commands.public_allowed.empty()) {
            config.commands.public_allowed = merged.public_allowed;
        }
        if (config.commands.denied.empty()) {
            config.commands.denied = merged.denied;
        }
        if (config.commands.groups.empty()) {
            config.commands.groups = merged.groups;
        }
    }

    config.forward = parse_forward(find_field(root, "forward"));
    config.format = parse_format(root);
    config.whitelist = parse_whitelist(find_field(root, "whitelist"));
    config.status = parse_status(find_field(root, "status"));
    config.debug = parse_optional_bool(find_field(root, "debug"), "debug", false);

    return config;
}

PureConfig ConfigLoader::load_file(const std::filesystem::path& file_path) {
    std::ifstream ifs(file_path, std::ios::in | std::ios::binary);
    if (!ifs.is_open()) {
        throw ConfigException("无法读取配置文件：" + file_path.string());
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (ifs.bad()) {
        throw ConfigException("读取配置文件发生 I/O 错误：" + file_path.string());
    }
    return parse(oss.str());
}

} // namespace kurobridge::purebe::core::business
