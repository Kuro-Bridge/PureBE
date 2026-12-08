#include "kurobridge/purebe/core/server/peer_session.hpp"

#include "kurobridge/purebe/core/server/command_output_chunker.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace kurobridge::purebe::core::server {

namespace {

constexpr std::size_t kLogPreviewLimit = 200;

std::string preview_text(std::string_view text) {
    if (text.size() <= kLogPreviewLimit) {
        return std::string(text);
    }
    return std::string(text.substr(0, kLogPreviewLimit));
}

bool ends_with(std::string_view text, std::string_view suffix) noexcept {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

protocol::Frame make_error_result_frame(std::string_view request_type,
                                        const std::string& request_id, std::string error,
                                        std::string_view code) {
    protocol::ErrorBody err{
        .error = std::move(error),
        .code = std::string(code),
    };
    return protocol::FrameCodec::make_request(std::string(request_type) + "_result", request_id,
                                              protocol::to_json(err));
}

} // namespace

PeerSession::PeerSession(WsConnection& connection, const SessionConfig& config,
                         BusinessHooks& hooks, KbLogger& logger, Clock::time_point connected_at)
    : connection_(connection), config_(config), hooks_(hooks), logger_(logger),
      connected_at_(connected_at), last_activity_at_(connected_at) {}

bool PeerSession::constant_time_equals(std::string_view expected,
                                       std::string_view actual) noexcept {
    const std::size_t max_len = std::max(expected.size(), actual.size());
    volatile std::uint8_t diff = expected.size() == actual.size() ? 0U : 1U;
    for (std::size_t i = 0; i < max_len; ++i) {
        const std::uint8_t lhs = i < expected.size() ? static_cast<std::uint8_t>(expected[i]) : 0U;
        const std::uint8_t rhs = i < actual.size() ? static_cast<std::uint8_t>(actual[i]) : 0U;
        diff = static_cast<std::uint8_t>(diff | static_cast<std::uint8_t>(lhs ^ rhs));
    }
    return diff == 0U;
}

void PeerSession::on_activity(Clock::time_point now) noexcept {
    last_activity_at_ = now;
}

void PeerSession::on_text_message(std::string_view text, Clock::time_point now) {
    if (state() == SessionState::Closed) {
        return;
    }

    on_activity(now);

    protocol::Frame frame;
    try {
        frame = protocol::FrameCodec::parse_wire(text);
    } catch (const protocol::WireFormatException&) {
        logger_.warn("对端帧线格式校验失败，丢弃：" + preview_text(text));
        return;
    }

    const std::string& type = frame.type;
    if (type == "hello") {
        if (established()) {
            logger_.warn("对端 " + describe_peer() + " 重复 hello，忽略");
            return;
        }
        try {
            const auto body = protocol::InboundFrames::parse_hello(frame);
            handle_hello(*frame.id, body);
        } catch (const protocol::FrameValidationException& invalid) {
            // 1.0.0 握手契约：非法 hello 不回执 hello_ack，立即 close 1002。
            logger_.warn(std::string("非法 hello 帧，立即关闭连接：") + invalid.what());
            timeout_triggered_ = true;
            connection_.close(WsCloseCodes::kProtocolError, "invalid hello");
        }
        return;
    }

    if (!established()) {
        // 1.0.0 握手契约：握手完成前任何非 hello 帧（含未知帧）均静默拒绝/丢弃，不回执。
        logger_.warn("握手完成前收到非 hello 帧 " + type + "，拒绝并丢弃");
        return;
    }

    if (!protocol::InboundFrames::is_known_type(type)) {
        handle_unknown_frame(frame);
        return;
    }

    if (!handle_established_frame(frame)) {
        logger_.warn("对端 " + type + " 帧校验失败，丢弃：" + preview_text(text));
    }
}

void PeerSession::check_timeouts(Clock::time_point now) {
    const SessionState current = state();
    if (current == SessionState::Closed || timeout_triggered_ || !connection_.is_open()) {
        return;
    }

    if (current == SessionState::AwaitingHello && config_.hello_timeout_ms > 0) {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - connected_at_).count();
        if (elapsed >= static_cast<std::int64_t>(config_.hello_timeout_ms)) {
            timeout_triggered_ = true;
            logger_.warn("连接 " + describe_peer() + " 等待 hello 超时，关闭");
            connection_.close(WsCloseCodes::kProtocolError, "hello timeout");
            return;
        }
    }

    if (config_.idle_timeout_ms > 0) {
        const auto idle =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_activity_at_).count();
        if (idle >= static_cast<std::int64_t>(config_.idle_timeout_ms)) {
            timeout_triggered_ = true;
            logger_.warn("对端 " + describe_peer() + " 超过 " +
                         std::to_string(config_.idle_timeout_ms) + "ms 无活跃帧，判定断开");
            connection_.close(WsCloseCodes::kGoingAway, "idle timeout");
        }
    }
}

void PeerSession::on_close() {
    const SessionState previous = state_.exchange(SessionState::Closed, std::memory_order_acq_rel);
    if (close_notified_) {
        return;
    }
    close_notified_ = true;

    if (previous == SessionState::Established && !peer_id_.empty()) {
        logger_.info("对端 " + peer_id_ + " 断开");
        hooks_.on_peer_disconnected(peer_id_);
    } else {
        logger_.debug("未握手连接关闭");
    }
}

void PeerSession::shutdown() {
    if (connection_.is_open()) {
        connection_.close(WsCloseCodes::kGoingAway, "server shutdown");
    }
}

bool PeerSession::send_text(std::string_view text) {
    if (!established() || !connection_.is_open()) {
        return false;
    }
    connection_.send_text(text);
    return true;
}

bool PeerSession::send_frame(const protocol::Frame& frame) {
    return send_text(protocol::FrameCodec::encode(frame));
}

void PeerSession::handle_hello(const std::string& request_id, const protocol::HelloBody& body) {
    if (established()) {
        logger_.warn("对端 " + body.peer_id + " 重复 hello，忽略");
        return;
    }

    // 顺序固定：版本协商先于 token 鉴权。
    if (!protocol::VersionCompat::is_compatible(body.protocol_version)) {
        reject_hello(request_id, "protocol version mismatch: peer=" + body.protocol_version,
                     protocol::ErrorCodes::kProtocolVersionMismatch, WsCloseCodes::kProtocolError);
        return;
    }

    if (!config_.token.empty()) {
        const std::string_view peer_token =
            body.token.has_value() ? std::string_view(*body.token) : std::string_view{};
        if (!constant_time_equals(config_.token, peer_token)) {
            reject_hello(request_id, "auth failed", protocol::ErrorCodes::kAuthFailed,
                         WsCloseCodes::kPolicyViolation);
            return;
        }
    }

    negotiated_capabilities_ = negotiate_capabilities(body.capabilities);
    peer_id_ = body.peer_id;
    state_.store(SessionState::Established, std::memory_order_release);

    protocol::HelloAckOkBody ack_ok{
        .server_id = config_.server_id,
        .version = config_.server_version,
        .protocol_version = std::string(protocol::ProtocolVersions::kProtocolVersion),
        .channel_bindings = hooks_.channel_bindings(),
        .capabilities = negotiated_capabilities_.empty()
                            ? std::nullopt
                            : std::optional<std::vector<std::string>>(negotiated_capabilities_),
    };

    const auto ack_frame = protocol::FrameCodec::make_request(
        "hello_ack", request_id, protocol::to_json(protocol::HelloAckBody{std::move(ack_ok)}));
    connection_.send_text(protocol::FrameCodec::encode(ack_frame));

    std::string log_msg = "对端 " + body.peer_id + " 握手成功（platform=" + body.platform;
    if (body.client.has_value()) {
        log_msg += "，client=" + *body.client;
    }
    log_msg += "）";
    logger_.info(log_msg);

    hooks_.on_peer_connected(peer_id_, negotiated_capabilities_);
}

void PeerSession::reject_hello(const std::string& request_id, std::string_view error,
                               std::string_view code, std::uint16_t close_code) {
    timeout_triggered_ = true;
    protocol::ErrorBody err_body{
        .error = std::string(error),
        .code = std::string(code),
    };
    const auto ack_frame = protocol::FrameCodec::make_request(
        "hello_ack", request_id, protocol::to_json(protocol::HelloAckBody{std::move(err_body)}));
    connection_.send_text(protocol::FrameCodec::encode(ack_frame));
    connection_.close(close_code, error);
    logger_.warn("握手被拒：" + std::string(error));
}

bool PeerSession::handle_established_frame(const protocol::Frame& frame) {
    const std::string& type = frame.type;
    try {
        if (type == "ping") {
            const auto ping = protocol::InboundFrames::parse_ping(frame);
            const auto pong = protocol::FrameCodec::make_request(
                "pong", *frame.id, protocol::to_json(protocol::PongBody{ping.timestamp}));
            connection_.send_text(protocol::FrameCodec::encode(pong));
            return true;
        }
        if (type == "chat") {
            const auto chat = protocol::InboundFrames::parse_platform_chat(frame);
            hooks_.on_platform_chat(chat);
            return true;
        }
        if (type == "command") {
            const auto command = protocol::InboundFrames::parse_command(frame);
            handle_command(*frame.id, command);
            return true;
        }
        if (type == "query") {
            const auto query = protocol::InboundFrames::parse_query(frame);
            answer_query(*frame.id, query.kind);
            return true;
        }
        return false;
    } catch (const protocol::FrameValidationException& invalid) {
        if (frame.id.has_value() && (type == "command" || type == "query")) {
            logger_.warn("对端 " + type + " 请求参数校验失败，回执 INVALID_PARAMS：" +
                         invalid.what());
            const auto err_frame = make_error_result_frame(type, *frame.id, invalid.what(),
                                                           protocol::ErrorCodes::kInvalidParams);
            connection_.send_text(protocol::FrameCodec::encode(err_frame));
            return true;
        }
        return false;
    }
}

void PeerSession::handle_unknown_frame(const protocol::Frame& frame) {
    const std::string& type = frame.type;
    if (!frame.id.has_value()) {
        logger_.debug("收到未知事件帧 " + type + "，忽略");
        return;
    }
    if (ends_with(type, "_result")) {
        logger_.debug("收到未知响应帧 " + type + "，忽略（响应不回执，防乒乓循环）");
        return;
    }
    logger_.debug("收到未知请求帧 " + type + "，回执 unknown frame type");
    const auto err_frame = make_error_result_frame(type, *frame.id, "unknown frame type",
                                                   protocol::ErrorCodes::kUnknownFrameType);
    connection_.send_text(protocol::FrameCodec::encode(err_frame));
}

void PeerSession::handle_command(const std::string& request_id, const protocol::CommandBody& body) {
    try {
        const auto result = hooks_.on_command(body);
        if (!result.has_value()) {
            logger_.warn("收到 command 帧但业务处理未注册，回执失败");
            send_command_result(request_id,
                                protocol::ErrorBody{
                                    .error = "command handler not available",
                                    .code = std::string(protocol::ErrorCodes::kUnavailable),
                                });
            return;
        }
        send_command_result(request_id, *result);
    } catch (const std::exception& ex) {
        logger_.error(std::string("command 处理抛出异常：") + ex.what());
        const std::string reason =
            (ex.what() != nullptr && ex.what()[0] != '\0') ? ex.what() : "command execution failed";
        send_command_result(request_id,
                            protocol::ErrorBody{
                                .error = reason,
                                .code = std::string(protocol::ErrorCodes::kInternalError),
                            });
    }
}

void PeerSession::send_command_result(const std::string& request_id,
                                      const protocol::CommandResultBody& body) {
    if (!established() || !connection_.is_open()) {
        return;
    }

    const bool allow_streaming =
        has_capability(protocol::ProtocolVersions::kCapabilityCommandStreaming);
    const auto chunks =
        allow_streaming
            ? CommandOutputChunker::chunk_if_needed(body, config_.command_chunk_threshold)
            : std::vector<protocol::CommandResultBody>{body};

    for (const auto& chunk : chunks) {
        const auto frame = protocol::FrameCodec::make_request("command_result", request_id,
                                                              protocol::to_json(chunk));
        connection_.send_text(protocol::FrameCodec::encode(frame));
    }
}

void PeerSession::answer_query(const std::string& request_id, protocol::QueryKind kind) {
    protocol::QueryResultBody result = protocol::ErrorBody{
        .error = "no status yet",
        .code = std::string(protocol::ErrorCodes::kUnavailable),
    };

    switch (kind) {
    case protocol::QueryKind::Status: {
        const auto snapshot = hooks_.latest_status();
        if (snapshot.has_value()) {
            result = protocol::QueryStatusOkBody{.data = *snapshot};
        }
        break;
    }
    case protocol::QueryKind::Bindings: {
        result = protocol::QueryBindingsOkBody{.data = hooks_.channel_bindings()};
        break;
    }
    case protocol::QueryKind::Players: {
        const auto snapshot = hooks_.latest_status();
        if (snapshot.has_value()) {
            result = protocol::QueryPlayersOkBody{
                .data = snapshot->players.value_or(std::vector<std::string>{}),
            };
        }
        break;
    }
    }

    const auto frame =
        protocol::FrameCodec::make_request("query_result", request_id, protocol::to_json(result));
    connection_.send_text(protocol::FrameCodec::encode(frame));
}

std::vector<std::string> PeerSession::negotiate_capabilities(
    const std::optional<std::vector<std::string>>& client_caps) const {
    if (!client_caps.has_value() || client_caps->empty()) {
        return {};
    }
    std::vector<std::string> negotiated;
    for (const auto& server_cap : config_.server_capabilities) {
        const bool supported =
            std::find(client_caps->begin(), client_caps->end(), server_cap) != client_caps->end();
        const bool already_added =
            std::find(negotiated.begin(), negotiated.end(), server_cap) != negotiated.end();
        if (supported && !already_added) {
            negotiated.push_back(server_cap);
        }
    }
    return negotiated;
}

bool PeerSession::has_capability(std::string_view capability) const noexcept {
    return std::find(negotiated_capabilities_.begin(), negotiated_capabilities_.end(),
                     capability) != negotiated_capabilities_.end();
}

std::string PeerSession::describe_peer() const {
    return peer_id_.empty() ? "（未握手）" : peer_id_;
}

} // namespace kurobridge::purebe::core::server
