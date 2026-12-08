#include "frame_detail.hpp"

#include <algorithm>
#include <utility>

namespace kurobridge::purebe::core::protocol {

bool InboundFrames::is_known_type(std::string_view type) noexcept {
    return std::find(kWsInboundTypes.begin(), kWsInboundTypes.end(), type) != kWsInboundTypes.end();
}

void InboundFrames::validate(const Frame& frame) {
    if (frame.type == "hello") {
        (void)parse_hello(frame);
        return;
    }
    if (frame.type == "ping") {
        (void)parse_ping(frame);
        return;
    }
    if (frame.type == "chat") {
        (void)parse_platform_chat(frame);
        return;
    }
    if (frame.type == "command") {
        (void)parse_command(frame);
        return;
    }
    if (frame.type == "query") {
        (void)parse_query(frame);
        return;
    }
    throw FrameValidationException("未知收帧 type：" + frame.type);
}

HelloBody InboundFrames::parse_hello(const Frame& frame) {
    detail::require_frame_type(frame, "hello");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    return HelloBody{
        .peer_id = detail::require_non_empty_string(body, "peerId"),
        .platform = detail::require_non_empty_string(body, "platform"),
        .version = detail::require_non_empty_string(body, "version"),
        .protocol_version = detail::require_semver(body, "protocolVersion"),
        .token = detail::optional_non_empty_string(body, "token"),
        .client = detail::optional_non_empty_string(body, "client"),
        .capabilities = detail::optional_capabilities(body, "capabilities"),
    };
}

PingBody InboundFrames::parse_ping(const Frame& frame) {
    detail::require_frame_type(frame, "ping");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    return PingBody{
        .timestamp = detail::require_non_negative_uint64(body, "timestamp"),
    };
}

PlatformChatBody InboundFrames::parse_platform_chat(const Frame& frame) {
    detail::require_frame_type(frame, "chat");
    frame.require_event_header();
    const auto& body = detail::require_object(frame.body);
    return PlatformChatBody{
        .channel = detail::require_non_empty_string(body, "channel"),
        .sender = detail::require_non_empty_string(body, "sender"),
        .content = detail::require_non_empty_string(body, "content"),
    };
}

CommandBody InboundFrames::parse_command(const Frame& frame) {
    detail::require_frame_type(frame, "command");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    auto command = detail::require_non_empty_string(body, "command");
    const auto& source = detail::require_object_field(body, "source");
    return CommandBody{
        .command = std::move(command),
        .source =
            CommandSource{
                .channel = detail::require_non_empty_string(source, "channel"),
                .user_id = detail::require_non_empty_string(source, "userId"),
            },
    };
}

QueryBody InboundFrames::parse_query(const Frame& frame) {
    detail::require_frame_type(frame, "query");
    frame.require_request_id();
    const auto& body = detail::require_object(frame.body);
    const auto kind_str = detail::require_non_empty_string(body, "kind");
    const auto kind = parse_query_kind(kind_str);
    if (!kind.has_value()) {
        throw FrameValidationException("query.kind 必须是 status、bindings 或 players：" +
                                       kind_str);
    }
    return QueryBody{.kind = *kind};
}

} // namespace kurobridge::purebe::core::protocol
