#include "kurobridge/purebe/core/business/bridge_relay.hpp"

#include <sstream>
#include <utility>

namespace kurobridge::purebe::core::business {

BridgeRelay::BridgeRelay(PlatformAdapter& adapter, ConfigBindingStore& bindings,
                         std::shared_ptr<ForwardRules> rules, std::shared_ptr<AdminTable> admins,
                         std::shared_ptr<MessageFormatter> formatter, server::KbLogger& logger)
    : adapter_(adapter), bindings_(bindings), logger_(logger),
      rules_(rules ? std::move(rules) : std::make_shared<ForwardRules>()),
      admins_(admins ? std::move(admins) : std::make_shared<AdminTable>()),
      formatter_(formatter ? std::move(formatter) : std::make_shared<MessageFormatter>()) {}

void BridgeRelay::attach_server(server::WsServer* ws_server) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    ws_server_ = ws_server;
}

void BridgeRelay::replace_rules(std::shared_ptr<ForwardRules> next_rules) {
    if (!next_rules) {
        return;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    rules_ = std::move(next_rules);
}

void BridgeRelay::replace_admins(std::shared_ptr<AdminTable> next_admins) {
    if (!next_admins) {
        return;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    admins_ = std::move(next_admins);
}

void BridgeRelay::replace_formatter(std::shared_ptr<MessageFormatter> next_formatter) {
    if (!next_formatter) {
        return;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    formatter_ = std::move(next_formatter);
}

void BridgeRelay::set_whitelist_service(std::shared_ptr<WhitelistService> service) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    whitelist_service_ = std::move(service);
}

void BridgeRelay::set_server_id(std::string server_id) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    server_id_ = std::move(server_id);
}

void BridgeRelay::set_live_query_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    live_query_enabled_ = enabled;
}

void BridgeRelay::on_platform_chat(const protocol::PlatformChatBody& body) {
    if (!bindings_.is_bound(body.channel)) {
        logger_.debug("平台消息来自未绑定频道 " + body.channel + "，丢弃");
        return;
    }

    std::shared_ptr<ForwardRules> current_rules;
    std::shared_ptr<MessageFormatter> current_formatter;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        current_rules = rules_;
        current_formatter = formatter_;
    }

    if (!current_rules->should_forward(ForwardContext{
            .direction = ForwardDirection::PlatformToGame,
            .channel = body.channel,
            .event_type = "chat",
            .content = body.content,
        })) {
        logger_.debug("平台消息被转发规则拦截（channel=" + body.channel + "），丢弃");
        return;
    }

    const std::string rendered = current_formatter->format_platform_chat(body);
    adapter_.run_on_main_thread(
        [&adapter = adapter_, rendered]() { adapter.broadcast_message(rendered); });
}

std::optional<protocol::CommandResultBody>
BridgeRelay::on_command(const protocol::CommandBody& body) {
    const bool channel_bound = bindings_.is_bound(body.source.channel);

    std::shared_ptr<AdminTable> current_admins;
    std::shared_ptr<WhitelistService> current_wl;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        current_admins = admins_;
        current_wl = whitelist_service_;
    }

    if (current_wl) {
        if (auto handled = current_wl->try_handle(body, *current_admins, channel_bound)) {
            return handled;
        }
    }

    if (!current_admins->can_execute(body.source.channel, body.source.user_id, body.command,
                                     channel_bound)) {
        logger_.warn("未授权来源执行命令被拒绝：channel=" + body.source.channel +
                     " userId=" + body.source.user_id + " command=" + body.command);
        return protocol::CommandResultBody{protocol::ErrorBody{
            .error = "forbidden",
            .code = std::string(protocol::ErrorCodes::kForbidden),
        }};
    }

    const CommandResult result = adapter_.execute_command(body.command);
    if (!result.success) {
        return protocol::CommandResultBody{protocol::ErrorBody{
            .error = result.output.empty() ? "command execution failed" : result.output,
            .code = std::string(protocol::ErrorCodes::kInternalError),
        }};
    }

    protocol::CommandResultOkBody ok{};
    ok.output = split_output_lines(result.output);
    return protocol::CommandResultBody{std::move(ok)};
}

std::optional<protocol::StatusSnapshot> BridgeRelay::latest_status() const {
    bool should_collect = false;
    std::optional<protocol::StatusSnapshot> cached;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cached = cached_status_;
        should_collect = live_query_enabled_ || !cached.has_value();
    }

    if (should_collect) {
        try {
            const ServerStatusInfo info = adapter_.server_status();
            std::vector<std::string> player_names;
            player_names.reserve(info.players.size());
            for (const auto& player : info.players) {
                player_names.push_back(player.name);
            }
            protocol::StatusSnapshot snapshot{
                .tps = info.tps,
                .online_players = info.online_players,
                .uptime_seconds = info.uptime_seconds,
                .players = std::move(player_names),
            };
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                cached_status_ = snapshot;
            }
            return snapshot;
        } catch (const std::exception& ex) {
            logger_.warn(std::string("实时采集服务器状态失败，回退缓存快照：") + ex.what());
        }
    }

    return cached;
}

std::vector<std::string> BridgeRelay::channel_bindings() const {
    return bindings_.bound_channels();
}

std::size_t BridgeRelay::on_player_chat(std::string_view player_name, std::string_view content,
                                        std::optional<std::string> player_uuid) {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::shared_ptr<MessageFormatter> current_formatter;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        current_formatter = formatter_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr) {
        return 0U;
    }

    const std::string formatted =
        current_formatter->format_game_chat(player_name, content, server_id);
    std::size_t total_delivered = 0U;
    const auto channels = bindings_.bound_channels();
    for (const auto& channel : channels) {
        if (!current_rules->should_forward(ForwardContext{
                .direction = ForwardDirection::GameToPlatform,
                .channel = channel,
                .event_type = "chat",
                .content = content,
            })) {
            continue;
        }
        protocol::GameChatBody body{
            .channel = channel,
            .player = {.player_name = std::string(player_name), .player_uuid = player_uuid},
            .content = formatted,
            .meta = make_meta(server_id),
        };
        total_delivered += server_ptr->broadcast(
            protocol::FrameCodec::make_event("chat", protocol::to_json(body)));
    }
    return total_delivered;
}

std::size_t BridgeRelay::on_player_join(std::string_view player_name,
                                        std::optional<std::string> player_uuid) {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr) {
        return 0U;
    }

    std::size_t total_delivered = 0U;
    for (const auto& channel : bindings_.bound_channels()) {
        if (!current_rules->should_forward(ForwardContext{
                .direction = ForwardDirection::GameToPlatform,
                .channel = channel,
                .event_type = "join",
                .content = {},
            })) {
            continue;
        }
        protocol::JoinBody body{
            .channel = channel,
            .player = {.player_name = std::string(player_name), .player_uuid = player_uuid},
            .meta = make_meta(server_id),
        };
        total_delivered += server_ptr->broadcast(
            protocol::FrameCodec::make_event("join", protocol::to_json(body)));
    }
    return total_delivered;
}

std::size_t BridgeRelay::on_player_leave(std::string_view player_name,
                                         std::optional<std::string> player_uuid) {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr) {
        return 0U;
    }

    if (current_rules->should_suppress_leave(player_name)) {
        logger_.debug("玩家 " + std::string(player_name) + " 刚被踢出/封禁，抑制重复 leave 事件");
        return 0U;
    }

    std::size_t total_delivered = 0U;
    for (const auto& channel : bindings_.bound_channels()) {
        if (!current_rules->should_forward(ForwardContext{
                .direction = ForwardDirection::GameToPlatform,
                .channel = channel,
                .event_type = "leave",
                .content = {},
            })) {
            continue;
        }
        protocol::LeaveBody body{
            .channel = channel,
            .player = {.player_name = std::string(player_name), .player_uuid = player_uuid},
            .meta = make_meta(server_id),
        };
        total_delivered += server_ptr->broadcast(
            protocol::FrameCodec::make_event("leave", protocol::to_json(body)));
    }
    return total_delivered;
}

std::size_t BridgeRelay::on_player_death(std::string_view player_name, std::string_view message,
                                         std::optional<std::string> player_uuid) {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr) {
        return 0U;
    }

    std::size_t total_delivered = 0U;
    for (const auto& channel : bindings_.bound_channels()) {
        if (!current_rules->should_forward(ForwardContext{
                .direction = ForwardDirection::GameToPlatform,
                .channel = channel,
                .event_type = "death",
                .content = message,
            })) {
            continue;
        }
        protocol::DeathBody body{
            .channel = channel,
            .player = {.player_name = std::string(player_name), .player_uuid = player_uuid},
            .message = std::string(message),
            .meta = make_meta(server_id),
        };
        total_delivered += server_ptr->broadcast(
            protocol::FrameCodec::make_event("death", protocol::to_json(body)));
    }
    return total_delivered;
}

std::size_t BridgeRelay::on_player_kick(std::string_view player_name, std::string_view reason,
                                        std::optional<std::string> operator_name,
                                        std::optional<std::string> player_uuid) {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }

    current_rules->record_kick(player_name);
    if (server_ptr == nullptr) {
        return 0U;
    }

    std::size_t total_delivered = 0U;
    for (const auto& channel : bindings_.bound_channels()) {
        if (!current_rules->should_forward(ForwardContext{
                .direction = ForwardDirection::GameToPlatform,
                .channel = channel,
                .event_type = "kick",
                .content = reason,
            })) {
            continue;
        }
        protocol::KickBody body{
            .channel = channel,
            .player = {.player_name = std::string(player_name), .player_uuid = player_uuid},
            .reason = std::string(reason),
            .operator_name = operator_name,
            .meta = make_meta(server_id),
        };
        total_delivered += server_ptr->broadcast(
            protocol::FrameCodec::make_event("kick", protocol::to_json(body)));
    }
    return total_delivered;
}

std::size_t BridgeRelay::on_player_ban(std::string_view player_name, std::string_view reason,
                                       std::optional<std::string> operator_name,
                                       std::optional<std::string> player_uuid) {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }

    current_rules->record_kick(player_name);
    if (server_ptr == nullptr) {
        return 0U;
    }

    std::size_t total_delivered = 0U;
    for (const auto& channel : bindings_.bound_channels()) {
        if (!current_rules->should_forward(ForwardContext{
                .direction = ForwardDirection::GameToPlatform,
                .channel = channel,
                .event_type = "ban",
                .content = reason,
            })) {
            continue;
        }
        protocol::BanBody body{
            .channel = channel,
            .player = {.player_name = std::string(player_name), .player_uuid = player_uuid},
            .reason = std::string(reason),
            .operator_name = operator_name,
            .meta = make_meta(server_id),
        };
        total_delivered +=
            server_ptr->broadcast(protocol::FrameCodec::make_event("ban", protocol::to_json(body)));
    }
    return total_delivered;
}

std::size_t BridgeRelay::push_status(const protocol::StatusSnapshot& snapshot) {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cached_status_ = snapshot;
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr || !current_rules->should_forward(ForwardContext{
                                     .direction = ForwardDirection::GameToPlatform,
                                     .channel = {},
                                     .event_type = "status",
                                     .content = {},
                                 })) {
        return 0U;
    }

    protocol::StatusBody body{
        .snapshot = snapshot,
        .meta = make_meta(server_id),
    };
    return server_ptr->broadcast(
        protocol::FrameCodec::make_event("status", protocol::to_json(body)));
}

std::size_t BridgeRelay::broadcast_server_start() {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr || !current_rules->should_forward(ForwardContext{
                                     .direction = ForwardDirection::GameToPlatform,
                                     .channel = {},
                                     .event_type = "server_start",
                                     .content = {},
                                 })) {
        return 0U;
    }

    protocol::ServerLifecycleBody body{.meta = make_meta(server_id)};
    return server_ptr->broadcast(
        protocol::FrameCodec::make_event("server_start", protocol::to_json(body)));
}

std::size_t BridgeRelay::broadcast_server_stop() {
    server::WsServer* server_ptr = nullptr;
    std::shared_ptr<ForwardRules> current_rules;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        current_rules = rules_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr || !current_rules->should_forward(ForwardContext{
                                     .direction = ForwardDirection::GameToPlatform,
                                     .channel = {},
                                     .event_type = "server_stop",
                                     .content = {},
                                 })) {
        return 0U;
    }

    protocol::ServerLifecycleBody body{.meta = make_meta(server_id)};
    return server_ptr->broadcast(
        protocol::FrameCodec::make_event("server_stop", protocol::to_json(body)));
}

std::size_t BridgeRelay::broadcast_bindings_updated() {
    server::WsServer* server_ptr = nullptr;
    std::string server_id;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        server_ptr = ws_server_;
        server_id = server_id_;
    }
    if (server_ptr == nullptr) {
        return 0U;
    }

    protocol::BindingsUpdatedBody body{
        .channel_bindings = bindings_.bound_channels(),
        .meta = make_meta(server_id),
    };
    return server_ptr->broadcast(
        protocol::FrameCodec::make_event("bindings_updated", protocol::to_json(body)));
}

protocol::EventEnvelopeMeta BridgeRelay::make_meta(const std::string& server_id) const {
    protocol::EventEnvelopeMeta meta{};
    if (!server_id.empty()) {
        meta.server_id = server_id;
    }
    meta.timestamp = now_epoch_ms();
    return meta;
}

std::uint64_t BridgeRelay::now_epoch_ms() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

std::vector<std::string> BridgeRelay::split_output_lines(std::string_view output) {
    std::vector<std::string> lines;
    if (output.empty()) {
        return lines;
    }
    std::istringstream iss{std::string(output)};
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

} // namespace kurobridge::purebe::core::business
