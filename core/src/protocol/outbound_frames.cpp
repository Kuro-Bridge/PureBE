#include "frame_detail.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace kurobridge::purebe::core::protocol {

bool OutboundFrames::is_known_type(std::string_view type) noexcept {
    return std::find(kWsOutboundTypes.begin(), kWsOutboundTypes.end(), type) !=
           kWsOutboundTypes.end();
}

void OutboundFrames::validate(const Frame& frame) {
    if (frame.type == "hello_ack") {
        (void)parse_hello_ack(frame);
        return;
    }
    if (frame.type == "pong") {
        (void)parse_pong(frame);
        return;
    }
    if (frame.type == "chat") {
        (void)parse_game_chat(frame);
        return;
    }
    if (frame.type == "join") {
        (void)parse_join(frame);
        return;
    }
    if (frame.type == "leave") {
        (void)parse_leave(frame);
        return;
    }
    if (frame.type == "death") {
        (void)parse_death(frame);
        return;
    }
    if (frame.type == "advancement") {
        (void)parse_advancement(frame);
        return;
    }
    if (frame.type == "kick") {
        (void)parse_kick(frame);
        return;
    }
    if (frame.type == "ban") {
        (void)parse_ban(frame);
        return;
    }
    if (frame.type == "broadcast") {
        (void)parse_broadcast(frame);
        return;
    }
    if (frame.type == "server_switch") {
        (void)parse_server_switch(frame);
        return;
    }
    if (frame.type == "status") {
        (void)parse_status(frame);
        return;
    }
    if (frame.type == "server_start") {
        (void)parse_server_start(frame);
        return;
    }
    if (frame.type == "server_stop") {
        (void)parse_server_stop(frame);
        return;
    }
    if (frame.type == "bindings_updated") {
        (void)parse_bindings_updated(frame);
        return;
    }
    if (frame.type == "command_result") {
        (void)parse_command_result(frame);
        return;
    }
    if (frame.type == "query_result") {
        (void)parse_query_result(frame);
        return;
    }
    throw FrameValidationException("未知出帧 type：" + frame.type);
}

HelloAckBody OutboundFrames::parse_hello_ack(const Frame& frame) {
    detail::require_frame_type(frame, "hello_ack");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    if (!detail::require_boolean(body, "ok")) {
        return detail::parse_error_body(body);
    }
    return HelloAckOkBody{
        .server_id = detail::require_non_empty_string(body, "serverId"),
        .version = detail::require_non_empty_string(body, "version"),
        .protocol_version = detail::require_semver(body, "protocolVersion"),
        .channel_bindings = detail::require_non_empty_string_array(body, "channelBindings"),
        .capabilities = detail::optional_capabilities(body, "capabilities"),
    };
}

PongBody OutboundFrames::parse_pong(const Frame& frame) {
    detail::require_frame_type(frame, "pong");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    return PongBody{
        .timestamp = detail::require_non_negative_uint64(body, "timestamp"),
    };
}

GameChatBody OutboundFrames::parse_game_chat(const Frame& frame) {
    detail::require_frame_type(frame, "chat");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return GameChatBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .content = detail::require_non_empty_string(body, "content"),
        .meta = detail::parse_event_meta(body),
    };
}

JoinBody OutboundFrames::parse_join(const Frame& frame) {
    detail::require_frame_type(frame, "join");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return JoinBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .meta = detail::parse_event_meta(body),
    };
}

LeaveBody OutboundFrames::parse_leave(const Frame& frame) {
    detail::require_frame_type(frame, "leave");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return LeaveBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .meta = detail::parse_event_meta(body),
    };
}

DeathBody OutboundFrames::parse_death(const Frame& frame) {
    detail::require_frame_type(frame, "death");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return DeathBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .message = detail::require_string(body, "message"),
        .meta = detail::parse_event_meta(body),
    };
}

AdvancementBody OutboundFrames::parse_advancement(const Frame& frame) {
    detail::require_frame_type(frame, "advancement");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    std::optional<AdvancementFrameType> frame_type;
    if (const auto raw = detail::optional_non_empty_string(body, "frameType"); raw.has_value()) {
        frame_type = parse_advancement_frame_type(*raw);
        if (!frame_type.has_value()) {
            throw FrameValidationException("frameType 必须是 task / goal / challenge");
        }
    }
    return AdvancementBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .advancement_key = detail::require_non_empty_string(body, "advancementKey"),
        .title = detail::require_non_empty_string(body, "title"),
        .frame_type = frame_type,
        .meta = detail::parse_event_meta(body),
    };
}

KickBody OutboundFrames::parse_kick(const Frame& frame) {
    detail::require_frame_type(frame, "kick");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return KickBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .reason = detail::require_string(body, "reason"),
        .operator_name = detail::optional_non_empty_string(body, "operator"),
        .meta = detail::parse_event_meta(body),
    };
}

BanBody OutboundFrames::parse_ban(const Frame& frame) {
    detail::require_frame_type(frame, "ban");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return BanBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .reason = detail::require_string(body, "reason"),
        .operator_name = detail::optional_non_empty_string(body, "operator"),
        .meta = detail::parse_event_meta(body),
    };
}

BroadcastBody OutboundFrames::parse_broadcast(const Frame& frame) {
    detail::require_frame_type(frame, "broadcast");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    std::optional<BroadcastLevel> level;
    if (const auto raw = detail::optional_non_empty_string(body, "level"); raw.has_value()) {
        level = parse_broadcast_level(*raw);
        if (!level.has_value()) {
            throw FrameValidationException("level 必须是 info / warn / error");
        }
    }
    return BroadcastBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .content = detail::require_non_empty_string(body, "content"),
        .source = detail::optional_non_empty_string(body, "source"),
        .level = level,
        .meta = detail::parse_event_meta(body),
    };
}

ServerSwitchBody OutboundFrames::parse_server_switch(const Frame& frame) {
    detail::require_frame_type(frame, "server_switch");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return ServerSwitchBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .player = detail::parse_player_identity(body),
        .from_server = detail::require_non_empty_string(body, "fromServer"),
        .to_server = detail::require_non_empty_string(body, "toServer"),
        .meta = detail::parse_event_meta(body),
    };
}

StatusBody OutboundFrames::parse_status(const Frame& frame) {
    detail::require_frame_type(frame, "status");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return StatusBody{
        .snapshot = detail::parse_status_snapshot(body),
        .meta = detail::parse_event_meta(body),
    };
}

ServerLifecycleBody OutboundFrames::parse_server_start(const Frame& frame) {
    detail::require_frame_type(frame, "server_start");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return ServerLifecycleBody{.meta = detail::parse_event_meta(body)};
}

ServerLifecycleBody OutboundFrames::parse_server_stop(const Frame& frame) {
    detail::require_frame_type(frame, "server_stop");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return ServerLifecycleBody{.meta = detail::parse_event_meta(body)};
}

BindingsUpdatedBody OutboundFrames::parse_bindings_updated(const Frame& frame) {
    detail::require_frame_type(frame, "bindings_updated");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return BindingsUpdatedBody{
        .channel_bindings = detail::require_non_empty_string_array(body, "channelBindings"),
        .meta = detail::parse_event_meta(body),
    };
}

CommandResultBody OutboundFrames::parse_command_result(const Frame& frame) {
    detail::require_frame_type(frame, "command_result");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    if (!detail::require_boolean(body, "ok")) {
        return detail::parse_error_body(body);
    }

    auto output = detail::optional_string_array(body, "output");
    const auto chunk_index = detail::optional_non_negative_uint64(body, "chunkIndex");
    const auto total_chunks = detail::optional_non_negative_uint64(body, "totalChunks");
    const auto is_final = detail::optional_boolean(body, "isFinal");

    const bool has_any_chunk =
        chunk_index.has_value() || total_chunks.has_value() || is_final.has_value();
    if (has_any_chunk) {
        if (!chunk_index.has_value() || !is_final.has_value()) {
            throw FrameValidationException(
                "分段 command_result 必须同时提供 chunkIndex 与 isFinal");
        }
        if (total_chunks.has_value()) {
            if (*total_chunks < 1) {
                throw FrameValidationException("totalChunks 必须是 >= 1 的整数");
            }
            if (*chunk_index >= *total_chunks) {
                throw FrameValidationException("chunkIndex 必须小于 totalChunks");
            }
            if (*is_final != (*chunk_index == *total_chunks - 1)) {
                throw FrameValidationException(
                    "isFinal 必须与 chunkIndex === totalChunks - 1 一致");
            }
        }
    }

    return CommandResultOkBody{
        .output = std::move(output),
        .chunk_index = chunk_index,
        .total_chunks = total_chunks,
        .is_final = is_final,
    };
}

QueryResultBody OutboundFrames::parse_query_result(const Frame& frame) {
    detail::require_frame_type(frame, "query_result");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    if (!detail::require_boolean(body, "ok")) {
        return detail::parse_error_body(body);
    }

    const auto kind_str = detail::require_non_empty_string(body, "kind");
    const auto kind = parse_query_kind(kind_str);
    if (!kind.has_value()) {
        throw FrameValidationException("query_result.kind 必须是 status、bindings 或 players：" +
                                       kind_str);
    }

    switch (*kind) {
    case QueryKind::Status: {
        const auto& data = detail::require_object_field(body, "data");
        return QueryStatusOkBody{.data = detail::parse_status_snapshot(data)};
    }
    case QueryKind::Bindings:
        return QueryBindingsOkBody{
            .data = detail::require_non_empty_string_array(body, "data"),
        };
    case QueryKind::Players:
        return QueryPlayersOkBody{
            .data = detail::require_non_empty_string_array(body, "data"),
        };
    }
    throw FrameValidationException("未知 query_result.kind：" + kind_str);
}

} // namespace kurobridge::purebe::core::protocol
