#pragma once

#include "kurobridge/purebe/core/protocol/messages.hpp"

#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::protocol {

// 线协议异常基类。
class ProtocolException : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// 第一段（线格式骨架）校验失败：非合法 JSON、根/header 非 object、type 非 snake_case、id 非 UUID。
class WireFormatException : public ProtocolException {
  public:
    using ProtocolException::ProtocolException;
};

// 第二段（方向分发与具体帧型）校验失败：未知 type、事件帧携带 id/多余 header 键、请求帧缺 id 或
// body 非法。
class FrameValidationException : public ProtocolException {
  public:
    using ProtocolException::ProtocolException;
};

// 线格式帧 {"header":{"type","id?"},"body"} 的内存表示。
// header 原样保留供事件帧严格键集校验；出帧编码时仅序列化 type/id，不透传 header 未知字段。
struct Frame {
    std::string type;
    std::optional<std::string> id;
    nlohmann::json header = nlohmann::json::object();
    nlohmann::json body = nlohmann::json::object();

    // 请求/响应帧形态断言：header.id 必填（UUID 格式已由 wire 段保证）。
    void require_request_id() const;

    // 事件帧形态断言：header 必须仅含 type 一个键（对齐 zod strictObject）。
    void require_event_header() const;
};

// 线格式编解码器：两段式第一段（wire 骨架校验）与出帧单行 JSON 编码。
class FrameCodec {
  public:
    // 从 JSON 文本解析并校验线格式骨架；失败抛 WireFormatException。
    [[nodiscard]] static Frame parse_wire(std::string_view text);

    // 从已解析的 JSON 对象校验线格式骨架；失败抛 WireFormatException。
    [[nodiscard]] static Frame parse_wire_json(const nlohmann::json& root);

    // 出帧转 JSON 对象（header 仅包含 type 与可选 id）。
    [[nodiscard]] static nlohmann::json to_json(const Frame& frame);

    // 出帧编码为单行 JSON 文本（可直接走 WS 文本帧）。
    [[nodiscard]] static std::string encode(const Frame& frame);

    // 便捷构建事件帧（无 id，严格 header）。
    [[nodiscard]] static Frame make_event(std::string type, nlohmann::json body);

    // 便捷构建请求/响应帧（含 id）。
    [[nodiscard]] static Frame make_request(std::string type, std::string id, nlohmann::json body);

    // 基础格式判定工具（供协议层与测试复用）。
    [[nodiscard]] static bool is_valid_type_name(std::string_view value) noexcept;
    [[nodiscard]] static bool is_valid_uuid(std::string_view value) noexcept;
    [[nodiscard]] static bool is_valid_error_code(std::string_view value) noexcept;
    [[nodiscard]] static bool is_valid_player_uuid(std::string_view value) noexcept;
};

// ---- 类型化消息体序列化（构造出站/测试帧用） ----

[[nodiscard]] nlohmann::json to_json(const ErrorBody& body);
[[nodiscard]] nlohmann::json to_json(const StatusSnapshot& snapshot);
[[nodiscard]] nlohmann::json to_json(const HelloBody& body);
[[nodiscard]] nlohmann::json to_json(const PingBody& body);
[[nodiscard]] nlohmann::json to_json(const PlatformChatBody& body);
[[nodiscard]] nlohmann::json to_json(const CommandBody& body);
[[nodiscard]] nlohmann::json to_json(const QueryBody& body);
[[nodiscard]] nlohmann::json to_json(const HelloAckBody& body);
[[nodiscard]] nlohmann::json to_json(const PongBody& body);
[[nodiscard]] nlohmann::json to_json(const GameChatBody& body);
[[nodiscard]] nlohmann::json to_json(const JoinBody& body);
[[nodiscard]] nlohmann::json to_json(const LeaveBody& body);
[[nodiscard]] nlohmann::json to_json(const DeathBody& body);
[[nodiscard]] nlohmann::json to_json(const AdvancementBody& body);
[[nodiscard]] nlohmann::json to_json(const KickBody& body);
[[nodiscard]] nlohmann::json to_json(const BanBody& body);
[[nodiscard]] nlohmann::json to_json(const BroadcastBody& body);
[[nodiscard]] nlohmann::json to_json(const ServerSwitchBody& body);
[[nodiscard]] nlohmann::json to_json(const StatusBody& body);
[[nodiscard]] nlohmann::json to_json(const ServerLifecycleBody& body);
[[nodiscard]] nlohmann::json to_json(const BindingsUpdatedBody& body);
[[nodiscard]] nlohmann::json to_json(const CommandResultBody& body);
[[nodiscard]] nlohmann::json to_json(const QueryResultBody& body);

// ---- 两段式第二段：入站帧（Peer -> Server）校验与解析 ----

class InboundFrames {
  public:
    [[nodiscard]] static bool is_known_type(std::string_view type) noexcept;
    static void validate(const Frame& frame);

    [[nodiscard]] static HelloBody parse_hello(const Frame& frame);
    [[nodiscard]] static PingBody parse_ping(const Frame& frame);
    [[nodiscard]] static PlatformChatBody parse_platform_chat(const Frame& frame);
    [[nodiscard]] static CommandBody parse_command(const Frame& frame);
    [[nodiscard]] static QueryBody parse_query(const Frame& frame);
};

// ---- 两段式第二段：出站帧（Server -> Peer）校验与解析 ----

class OutboundFrames {
  public:
    [[nodiscard]] static bool is_known_type(std::string_view type) noexcept;
    static void validate(const Frame& frame);

    [[nodiscard]] static HelloAckBody parse_hello_ack(const Frame& frame);
    [[nodiscard]] static PongBody parse_pong(const Frame& frame);
    [[nodiscard]] static GameChatBody parse_game_chat(const Frame& frame);
    [[nodiscard]] static JoinBody parse_join(const Frame& frame);
    [[nodiscard]] static LeaveBody parse_leave(const Frame& frame);
    [[nodiscard]] static DeathBody parse_death(const Frame& frame);
    [[nodiscard]] static AdvancementBody parse_advancement(const Frame& frame);
    [[nodiscard]] static KickBody parse_kick(const Frame& frame);
    [[nodiscard]] static BanBody parse_ban(const Frame& frame);
    [[nodiscard]] static BroadcastBody parse_broadcast(const Frame& frame);
    [[nodiscard]] static ServerSwitchBody parse_server_switch(const Frame& frame);
    [[nodiscard]] static StatusBody parse_status(const Frame& frame);
    [[nodiscard]] static ServerLifecycleBody parse_server_start(const Frame& frame);
    [[nodiscard]] static ServerLifecycleBody parse_server_stop(const Frame& frame);
    [[nodiscard]] static BindingsUpdatedBody parse_bindings_updated(const Frame& frame);
    [[nodiscard]] static CommandResultBody parse_command_result(const Frame& frame);
    [[nodiscard]] static QueryResultBody parse_query_result(const Frame& frame);
};

} // namespace kurobridge::purebe::core::protocol
