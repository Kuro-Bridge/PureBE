#include "frame_detail.hpp"

#include <string>
#include <variant>

namespace kurobridge::purebe::core::protocol {

nlohmann::json to_json(const ErrorBody& body) {
    nlohmann::json obj = {
        {"ok", false},
        {"error", body.error},
    };
    if (body.code.has_value()) {
        obj["code"] = *body.code;
    }
    return obj;
}

nlohmann::json to_json(const StatusSnapshot& snapshot) {
    nlohmann::json obj = {
        {"tps", snapshot.tps},
        {"onlinePlayers", snapshot.online_players},
        {"uptimeSeconds", snapshot.uptime_seconds},
    };
    if (snapshot.players.has_value()) {
        obj["players"] = *snapshot.players;
    }
    return obj;
}

nlohmann::json to_json(const HelloBody& body) {
    nlohmann::json obj = {
        {"peerId", body.peer_id},
        {"platform", body.platform},
        {"version", body.version},
        {"protocolVersion", body.protocol_version},
    };
    if (body.token.has_value()) {
        obj["token"] = *body.token;
    }
    if (body.client.has_value()) {
        obj["client"] = *body.client;
    }
    if (body.capabilities.has_value()) {
        obj["capabilities"] = *body.capabilities;
    }
    return obj;
}

nlohmann::json to_json(const PingBody& body) {
    return nlohmann::json{{"timestamp", body.timestamp}};
}

nlohmann::json to_json(const PlatformChatBody& body) {
    return nlohmann::json{
        {"channel", body.channel},
        {"sender", body.sender},
        {"content", body.content},
    };
}

nlohmann::json to_json(const CommandBody& body) {
    return nlohmann::json{
        {"command", body.command},
        {"source", {{"channel", body.source.channel}, {"userId", body.source.user_id}}},
    };
}

nlohmann::json to_json(const QueryBody& body) {
    return nlohmann::json{{"kind", std::string(to_string(body.kind))}};
}

nlohmann::json to_json(const HelloAckBody& body) {
    if (const auto* err = std::get_if<ErrorBody>(&body)) {
        return to_json(*err);
    }
    const auto& ok = std::get<HelloAckOkBody>(body);
    nlohmann::json obj = {
        {"ok", true},
        {"serverId", ok.server_id},
        {"version", ok.version},
        {"protocolVersion", ok.protocol_version},
        {"channelBindings", ok.channel_bindings},
    };
    if (ok.capabilities.has_value()) {
        obj["capabilities"] = *ok.capabilities;
    }
    return obj;
}

nlohmann::json to_json(const PongBody& body) {
    return nlohmann::json{{"timestamp", body.timestamp}};
}

nlohmann::json to_json(const GameChatBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"content", body.content},
    };
    detail::write_player_identity(obj, body.player);
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const JoinBody& body) {
    nlohmann::json obj = {{"channel", body.channel}};
    detail::write_player_identity(obj, body.player);
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const LeaveBody& body) {
    nlohmann::json obj = {{"channel", body.channel}};
    detail::write_player_identity(obj, body.player);
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const DeathBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"message", body.message},
    };
    detail::write_player_identity(obj, body.player);
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const AdvancementBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"advancementKey", body.advancement_key},
        {"title", body.title},
    };
    detail::write_player_identity(obj, body.player);
    if (body.frame_type.has_value()) {
        obj["frameType"] = std::string(to_string(*body.frame_type));
    }
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const KickBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"reason", body.reason},
    };
    detail::write_player_identity(obj, body.player);
    if (body.operator_name.has_value()) {
        obj["operator"] = *body.operator_name;
    }
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const BanBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"reason", body.reason},
    };
    detail::write_player_identity(obj, body.player);
    if (body.operator_name.has_value()) {
        obj["operator"] = *body.operator_name;
    }
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const BroadcastBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"content", body.content},
    };
    if (body.source.has_value()) {
        obj["source"] = *body.source;
    }
    if (body.level.has_value()) {
        obj["level"] = std::string(to_string(*body.level));
    }
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const ServerSwitchBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"fromServer", body.from_server},
        {"toServer", body.to_server},
    };
    detail::write_player_identity(obj, body.player);
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const StatusBody& body) {
    nlohmann::json obj = to_json(body.snapshot);
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const ServerLifecycleBody& body) {
    nlohmann::json obj = nlohmann::json::object();
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const BindingsUpdatedBody& body) {
    nlohmann::json obj = {{"channelBindings", body.channel_bindings}};
    detail::write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const CommandResultBody& body) {
    if (const auto* err = std::get_if<ErrorBody>(&body)) {
        return to_json(*err);
    }
    const auto& ok = std::get<CommandResultOkBody>(body);
    nlohmann::json obj = {{"ok", true}};
    if (ok.output.has_value()) {
        obj["output"] = *ok.output;
    }
    if (ok.chunk_index.has_value()) {
        obj["chunkIndex"] = *ok.chunk_index;
    }
    if (ok.total_chunks.has_value()) {
        obj["totalChunks"] = *ok.total_chunks;
    }
    if (ok.is_final.has_value()) {
        obj["isFinal"] = *ok.is_final;
    }
    return obj;
}

nlohmann::json to_json(const QueryResultBody& body) {
    if (const auto* err = std::get_if<ErrorBody>(&body)) {
        return to_json(*err);
    }
    if (const auto* status = std::get_if<QueryStatusOkBody>(&body)) {
        return nlohmann::json{
            {"ok", true},
            {"kind", "status"},
            {"data", to_json(status->data)},
        };
    }
    if (const auto* bindings = std::get_if<QueryBindingsOkBody>(&body)) {
        return nlohmann::json{
            {"ok", true},
            {"kind", "bindings"},
            {"data", bindings->data},
        };
    }
    const auto& players = std::get<QueryPlayersOkBody>(body);
    return nlohmann::json{
        {"ok", true},
        {"kind", "players"},
        {"data", players.data},
    };
}

} // namespace kurobridge::purebe::core::protocol
