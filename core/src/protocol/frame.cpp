#include "kurobridge/purebe/core/protocol/frame.hpp"

#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kurobridge::purebe::core::protocol {

namespace {

constexpr std::size_t kMaxCapabilities = 64;
constexpr double kMaxSafeIntDouble =
    9007199254740991.0; // 2^53 - 1，对齐 JS Number.MAX_SAFE_INTEGER

bool is_hex_digit(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

bool is_snake_case(std::string_view value) noexcept {
    if (value.empty()) {
        return false;
    }
    if (value[0] < 'a' || value[0] > 'z') {
        return false;
    }
    for (std::size_t i = 1; i < value.size(); ++i) {
        const char ch = value[i];
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool is_upper_snake_case(std::string_view value) noexcept {
    if (value.empty()) {
        return false;
    }
    if (value[0] < 'A' || value[0] > 'Z') {
        return false;
    }
    for (std::size_t i = 1; i < value.size(); ++i) {
        const char ch = value[i];
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

void require_frame_type(const Frame& frame, std::string_view expected) {
    if (frame.type != expected) {
        throw FrameValidationException("期望帧 " + std::string(expected) + "，实际 " + frame.type);
    }
}

const nlohmann::json& require_object(const nlohmann::json& node, std::string_view label = "body") {
    if (!node.is_object()) {
        throw FrameValidationException(std::string(label) + " 必须是 JSON object");
    }
    return node;
}

const nlohmann::json* find_field(const nlohmann::json& obj, std::string_view field) {
    const auto it = obj.find(field);
    if (it == obj.end()) {
        return nullptr;
    }
    return &(*it);
}

std::string require_non_empty_string(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr || !node->is_string()) {
        throw FrameValidationException(std::string(field) + " 必须是非空字符串");
    }
    const auto& str = node->get_ref<const std::string&>();
    if (str.empty()) {
        throw FrameValidationException(std::string(field) + " 必须是非空字符串");
    }
    return str;
}

std::string require_string(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr || !node->is_string()) {
        throw FrameValidationException(std::string(field) + " 必须是字符串");
    }
    return node->get<std::string>();
}

std::optional<std::string> optional_non_empty_string(const nlohmann::json& obj,
                                                     std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr) {
        return std::nullopt;
    }
    if (!node->is_string()) {
        throw FrameValidationException(std::string(field) + " 必须是非空字符串");
    }
    const auto& str = node->get_ref<const std::string&>();
    if (str.empty()) {
        throw FrameValidationException(std::string(field) + " 必须是非空字符串");
    }
    return str;
}

std::uint64_t parse_non_negative_uint64(const nlohmann::json& node, std::string_view field) {
    if (node.is_number_unsigned()) {
        return node.get<std::uint64_t>();
    }
    if (node.is_number_integer()) {
        const auto val = node.get<std::int64_t>();
        if (val < 0) {
            throw FrameValidationException(std::string(field) + " 必须是 >=0 的整数");
        }
        return static_cast<std::uint64_t>(val);
    }
    if (node.is_number_float()) {
        const double val = node.get<double>();
        if (!std::isfinite(val) || val < 0.0 || std::trunc(val) != val || val > kMaxSafeIntDouble) {
            throw FrameValidationException(std::string(field) + " 必须是 >=0 的整数");
        }
        return static_cast<std::uint64_t>(val);
    }
    throw FrameValidationException(std::string(field) + " 必须是 >=0 的整数");
}

std::uint64_t require_non_negative_uint64(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr) {
        throw FrameValidationException(std::string(field) + " 必须是 >=0 的整数");
    }
    return parse_non_negative_uint64(*node, field);
}

std::optional<std::uint64_t> optional_non_negative_uint64(const nlohmann::json& obj,
                                                          std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr) {
        return std::nullopt;
    }
    return parse_non_negative_uint64(*node, field);
}

double require_non_negative_double(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr || !node->is_number()) {
        throw FrameValidationException(std::string(field) + " 必须是 >=0 的数值");
    }
    const double val = node->get<double>();
    if (!std::isfinite(val) || val < 0.0) {
        throw FrameValidationException(std::string(field) + " 必须是 >=0 的数值");
    }
    return val;
}

bool require_boolean(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr || !node->is_boolean()) {
        throw FrameValidationException(std::string(field) + " 必须是布尔值");
    }
    return node->get<bool>();
}

std::optional<bool> optional_boolean(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr) {
        return std::nullopt;
    }
    if (!node->is_boolean()) {
        throw FrameValidationException(std::string(field) + " 必须是布尔值");
    }
    return node->get<bool>();
}

std::string require_semver(const nlohmann::json& obj, std::string_view field) {
    auto value = require_non_empty_string(obj, field);
    if (!VersionCompat::parse(value).has_value()) {
        throw FrameValidationException(std::string(field) + " 必须形如 主.次.补丁：" + value);
    }
    return value;
}

std::optional<std::string> optional_player_uuid(const nlohmann::json& obj, std::string_view field) {
    auto value = optional_non_empty_string(obj, field);
    if (!value.has_value()) {
        return std::nullopt;
    }
    if (!FrameCodec::is_valid_player_uuid(*value)) {
        throw FrameValidationException(std::string(field) + " 必须是 1..64 位可打印非空白 ASCII：" +
                                       *value);
    }
    return value;
}

std::optional<std::string> optional_error_code(const nlohmann::json& obj, std::string_view field) {
    auto value = optional_non_empty_string(obj, field);
    if (!value.has_value()) {
        return std::nullopt;
    }
    if (!FrameCodec::is_valid_error_code(*value)) {
        throw FrameValidationException(std::string(field) + " 必须是 UPPER_SNAKE_CASE 错误码：" +
                                       *value);
    }
    return value;
}

std::optional<std::vector<std::string>> optional_capabilities(const nlohmann::json& obj,
                                                              std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr) {
        return std::nullopt;
    }
    if (!node->is_array()) {
        throw FrameValidationException(std::string(field) + " 必须是字符串数组");
    }
    if (node->size() > kMaxCapabilities) {
        throw FrameValidationException(std::string(field) + " 最多允许 " +
                                       std::to_string(kMaxCapabilities) + " 项");
    }
    std::vector<std::string> values;
    values.reserve(node->size());
    for (const auto& elem : *node) {
        if (!elem.is_string() || !is_snake_case(elem.get_ref<const std::string&>())) {
            throw FrameValidationException(std::string(field) + " 的元素必须是 snake_case 字符串");
        }
        values.push_back(elem.get<std::string>());
    }
    return values;
}

std::vector<std::string> require_non_empty_string_array(const nlohmann::json& obj,
                                                        std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr || !node->is_array()) {
        throw FrameValidationException(std::string(field) + " 必须是字符串数组");
    }
    std::vector<std::string> values;
    values.reserve(node->size());
    for (const auto& elem : *node) {
        if (!elem.is_string() || elem.get_ref<const std::string&>().empty()) {
            throw FrameValidationException(std::string(field) + " 的元素必须是非空字符串");
        }
        values.push_back(elem.get<std::string>());
    }
    return values;
}

std::optional<std::vector<std::string>> optional_non_empty_string_array(const nlohmann::json& obj,
                                                                        std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr) {
        return std::nullopt;
    }
    if (!node->is_array()) {
        throw FrameValidationException(std::string(field) + " 必须是字符串数组");
    }
    std::vector<std::string> values;
    values.reserve(node->size());
    for (const auto& elem : *node) {
        if (!elem.is_string() || elem.get_ref<const std::string&>().empty()) {
            throw FrameValidationException(std::string(field) + " 的元素必须是非空字符串");
        }
        values.push_back(elem.get<std::string>());
    }
    return values;
}

std::optional<std::vector<std::string>> optional_string_array(const nlohmann::json& obj,
                                                              std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr) {
        return std::nullopt;
    }
    if (!node->is_array()) {
        throw FrameValidationException(std::string(field) + " 必须是字符串数组");
    }
    std::vector<std::string> values;
    values.reserve(node->size());
    for (const auto& elem : *node) {
        if (!elem.is_string()) {
            throw FrameValidationException(std::string(field) + " 的元素必须是字符串");
        }
        values.push_back(elem.get<std::string>());
    }
    return values;
}

const nlohmann::json& require_object_field(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr || !node->is_object()) {
        throw FrameValidationException(std::string(field) + " 必须是 JSON object");
    }
    return *node;
}

EventEnvelopeMeta parse_event_meta(const nlohmann::json& body) {
    return EventEnvelopeMeta{
        .server_id = optional_non_empty_string(body, "serverId"),
        .server_name = optional_non_empty_string(body, "serverName"),
        .timestamp = optional_non_negative_uint64(body, "timestamp"),
    };
}

PlayerIdentity parse_player_identity(const nlohmann::json& body) {
    return PlayerIdentity{
        .player_name = require_non_empty_string(body, "playerName"),
        .player_uuid = optional_player_uuid(body, "playerUuid"),
    };
}

StatusSnapshot parse_status_snapshot(const nlohmann::json& obj) {
    return StatusSnapshot{
        .tps = require_non_negative_double(obj, "tps"),
        .online_players = require_non_negative_uint64(obj, "onlinePlayers"),
        .uptime_seconds = require_non_negative_uint64(obj, "uptimeSeconds"),
        .players = optional_non_empty_string_array(obj, "players"),
    };
}

ErrorBody parse_error_body(const nlohmann::json& body) {
    return ErrorBody{
        .error = require_non_empty_string(body, "error"),
        .code = optional_error_code(body, "code"),
    };
}

void write_event_meta(nlohmann::json& obj, const EventEnvelopeMeta& meta) {
    if (meta.server_id.has_value()) {
        obj["serverId"] = *meta.server_id;
    }
    if (meta.server_name.has_value()) {
        obj["serverName"] = *meta.server_name;
    }
    if (meta.timestamp.has_value()) {
        obj["timestamp"] = *meta.timestamp;
    }
}

void write_player_identity(nlohmann::json& obj, const PlayerIdentity& player) {
    obj["playerName"] = player.player_name;
    if (player.player_uuid.has_value()) {
        obj["playerUuid"] = *player.player_uuid;
    }
}

} // namespace

// ---- Frame ----

void Frame::require_request_id() const {
    if (!id.has_value()) {
        throw FrameValidationException("帧 " + type + " 是请求/响应帧，header.id 必填");
    }
}

void Frame::require_event_header() const {
    if (id.has_value()) {
        throw FrameValidationException("帧 " + type + " 是事件帧，不得携带 id");
    }
    if (!header.is_object() || header.size() != 1 || !header.contains("type")) {
        throw FrameValidationException("帧 " + type + " 是事件帧，header 只允许 type 键");
    }
}

// ---- FrameCodec ----

bool FrameCodec::is_valid_type_name(std::string_view value) noexcept {
    return is_snake_case(value);
}

bool FrameCodec::is_valid_uuid(std::string_view value) noexcept {
    // canonical UUID: 8-4-4-4-12 共 36 字符
    if (value.size() != 36) {
        return false;
    }
    for (std::size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (value[i] != '-') {
                return false;
            }
        } else if (!is_hex_digit(value[i])) {
            return false;
        }
    }
    return true;
}

bool FrameCodec::is_valid_error_code(std::string_view value) noexcept {
    return is_upper_snake_case(value);
}

bool FrameCodec::is_valid_player_uuid(std::string_view value) noexcept {
    if (value.empty() || value.size() > 64) {
        return false;
    }
    for (const char ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x21 || byte > 0x7E) {
            return false;
        }
    }
    return true;
}

Frame FrameCodec::parse_wire(std::string_view text) {
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(text.begin(), text.end());
    } catch (const nlohmann::json::parse_error& err) {
        throw WireFormatException(std::string("帧不是合法 JSON：") + err.what());
    }
    return parse_wire_json(root);
}

Frame FrameCodec::parse_wire_json(const nlohmann::json& root) {
    if (!root.is_object()) {
        throw WireFormatException("帧根必须是 JSON object");
    }

    const auto* header_ptr = find_field(root, "header");
    if (header_ptr == nullptr || !header_ptr->is_object()) {
        throw WireFormatException("header 缺失或不是 object");
    }

    const auto* type_ptr = find_field(*header_ptr, "type");
    if (type_ptr == nullptr || !type_ptr->is_string()) {
        throw WireFormatException("header.type 必须是字符串");
    }

    const auto& type = type_ptr->get_ref<const std::string&>();
    if (!is_valid_type_name(type)) {
        throw WireFormatException("header.type 必须是小写 snake_case：" + type);
    }

    std::optional<std::string> id;
    const auto* id_ptr = find_field(*header_ptr, "id");
    if (id_ptr != nullptr) {
        if (!id_ptr->is_string() || !is_valid_uuid(id_ptr->get_ref<const std::string&>())) {
            throw WireFormatException("header.id 存在时必须是 canonical UUID");
        }
        id = id_ptr->get<std::string>();
    }

    const auto* body_ptr = find_field(root, "body");
    nlohmann::json body = (body_ptr != nullptr) ? *body_ptr : nlohmann::json(nullptr);

    return Frame{
        .type = type,
        .id = std::move(id),
        .header = *header_ptr,
        .body = std::move(body),
    };
}

nlohmann::json FrameCodec::to_json(const Frame& frame) {
    nlohmann::json header = {{"type", frame.type}};
    if (frame.id.has_value()) {
        header["id"] = *frame.id;
    }
    return nlohmann::json{
        {"header", std::move(header)},
        {"body", frame.body},
    };
}

std::string FrameCodec::encode(const Frame& frame) {
    return to_json(frame).dump();
}

Frame FrameCodec::make_event(std::string type, nlohmann::json body) {
    nlohmann::json header = {{"type", type}};
    return Frame{
        .type = std::move(type),
        .id = std::nullopt,
        .header = std::move(header),
        .body = std::move(body),
    };
}

Frame FrameCodec::make_request(std::string type, std::string id, nlohmann::json body) {
    nlohmann::json header = {{"type", type}, {"id", id}};
    return Frame{
        .type = std::move(type),
        .id = std::move(id),
        .header = std::move(header),
        .body = std::move(body),
    };
}

// ---- 消息体序列化 ----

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
    write_player_identity(obj, body.player);
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const JoinBody& body) {
    nlohmann::json obj = {{"channel", body.channel}};
    write_player_identity(obj, body.player);
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const LeaveBody& body) {
    nlohmann::json obj = {{"channel", body.channel}};
    write_player_identity(obj, body.player);
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const DeathBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"message", body.message},
    };
    write_player_identity(obj, body.player);
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const AdvancementBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"advancementKey", body.advancement_key},
        {"title", body.title},
    };
    write_player_identity(obj, body.player);
    if (body.frame_type.has_value()) {
        obj["frameType"] = std::string(to_string(*body.frame_type));
    }
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const KickBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"reason", body.reason},
    };
    write_player_identity(obj, body.player);
    if (body.operator_name.has_value()) {
        obj["operator"] = *body.operator_name;
    }
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const BanBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"reason", body.reason},
    };
    write_player_identity(obj, body.player);
    if (body.operator_name.has_value()) {
        obj["operator"] = *body.operator_name;
    }
    write_event_meta(obj, body.meta);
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
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const ServerSwitchBody& body) {
    nlohmann::json obj = {
        {"channel", body.channel},
        {"fromServer", body.from_server},
        {"toServer", body.to_server},
    };
    write_player_identity(obj, body.player);
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const StatusBody& body) {
    nlohmann::json obj = to_json(body.snapshot);
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const ServerLifecycleBody& body) {
    nlohmann::json obj = nlohmann::json::object();
    write_event_meta(obj, body.meta);
    return obj;
}

nlohmann::json to_json(const BindingsUpdatedBody& body) {
    nlohmann::json obj = {{"channelBindings", body.channel_bindings}};
    write_event_meta(obj, body.meta);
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

// ---- InboundFrames ----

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
    require_frame_type(frame, "hello");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    return HelloBody{
        .peer_id = require_non_empty_string(body, "peerId"),
        .platform = require_non_empty_string(body, "platform"),
        .version = require_non_empty_string(body, "version"),
        .protocol_version = require_semver(body, "protocolVersion"),
        .token = optional_non_empty_string(body, "token"),
        .client = optional_non_empty_string(body, "client"),
        .capabilities = optional_capabilities(body, "capabilities"),
    };
}

PingBody InboundFrames::parse_ping(const Frame& frame) {
    require_frame_type(frame, "ping");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    return PingBody{
        .timestamp = require_non_negative_uint64(body, "timestamp"),
    };
}

PlatformChatBody InboundFrames::parse_platform_chat(const Frame& frame) {
    require_frame_type(frame, "chat");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return PlatformChatBody{
        .channel = require_non_empty_string(body, "channel"),
        .sender = require_non_empty_string(body, "sender"),
        .content = require_non_empty_string(body, "content"),
    };
}

CommandBody InboundFrames::parse_command(const Frame& frame) {
    require_frame_type(frame, "command");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    auto command = require_non_empty_string(body, "command");
    const auto& source = require_object_field(body, "source");
    return CommandBody{
        .command = std::move(command),
        .source =
            CommandSource{
                .channel = require_non_empty_string(source, "channel"),
                .user_id = require_non_empty_string(source, "userId"),
            },
    };
}

QueryBody InboundFrames::parse_query(const Frame& frame) {
    require_frame_type(frame, "query");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    const auto kind_str = require_non_empty_string(body, "kind");
    const auto kind = parse_query_kind(kind_str);
    if (!kind.has_value()) {
        throw FrameValidationException("query.kind 必须是 status、bindings 或 players：" +
                                       kind_str);
    }
    return QueryBody{.kind = *kind};
}

// ---- OutboundFrames ----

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
    require_frame_type(frame, "hello_ack");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    if (!require_boolean(body, "ok")) {
        return parse_error_body(body);
    }
    return HelloAckOkBody{
        .server_id = require_non_empty_string(body, "serverId"),
        .version = require_non_empty_string(body, "version"),
        .protocol_version = require_semver(body, "protocolVersion"),
        .channel_bindings = require_non_empty_string_array(body, "channelBindings"),
        .capabilities = optional_capabilities(body, "capabilities"),
    };
}

PongBody OutboundFrames::parse_pong(const Frame& frame) {
    require_frame_type(frame, "pong");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    return PongBody{
        .timestamp = require_non_negative_uint64(body, "timestamp"),
    };
}

GameChatBody OutboundFrames::parse_game_chat(const Frame& frame) {
    require_frame_type(frame, "chat");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return GameChatBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .content = require_non_empty_string(body, "content"),
        .meta = parse_event_meta(body),
    };
}

JoinBody OutboundFrames::parse_join(const Frame& frame) {
    require_frame_type(frame, "join");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return JoinBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .meta = parse_event_meta(body),
    };
}

LeaveBody OutboundFrames::parse_leave(const Frame& frame) {
    require_frame_type(frame, "leave");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return LeaveBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .meta = parse_event_meta(body),
    };
}

DeathBody OutboundFrames::parse_death(const Frame& frame) {
    require_frame_type(frame, "death");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return DeathBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .message = require_string(body, "message"),
        .meta = parse_event_meta(body),
    };
}

AdvancementBody OutboundFrames::parse_advancement(const Frame& frame) {
    require_frame_type(frame, "advancement");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    std::optional<AdvancementFrameType> frame_type;
    if (const auto raw = optional_non_empty_string(body, "frameType"); raw.has_value()) {
        frame_type = parse_advancement_frame_type(*raw);
        if (!frame_type.has_value()) {
            throw FrameValidationException("frameType 必须是 task / goal / challenge");
        }
    }
    return AdvancementBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .advancement_key = require_non_empty_string(body, "advancementKey"),
        .title = require_non_empty_string(body, "title"),
        .frame_type = frame_type,
        .meta = parse_event_meta(body),
    };
}

KickBody OutboundFrames::parse_kick(const Frame& frame) {
    require_frame_type(frame, "kick");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return KickBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .reason = require_string(body, "reason"),
        .operator_name = optional_non_empty_string(body, "operator"),
        .meta = parse_event_meta(body),
    };
}

BanBody OutboundFrames::parse_ban(const Frame& frame) {
    require_frame_type(frame, "ban");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return BanBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .reason = require_string(body, "reason"),
        .operator_name = optional_non_empty_string(body, "operator"),
        .meta = parse_event_meta(body),
    };
}

BroadcastBody OutboundFrames::parse_broadcast(const Frame& frame) {
    require_frame_type(frame, "broadcast");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    std::optional<BroadcastLevel> level;
    if (const auto raw = optional_non_empty_string(body, "level"); raw.has_value()) {
        level = parse_broadcast_level(*raw);
        if (!level.has_value()) {
            throw FrameValidationException("level 必须是 info / warn / error");
        }
    }
    return BroadcastBody{
        .channel = require_non_empty_string(body, "channel"),
        .content = require_non_empty_string(body, "content"),
        .source = optional_non_empty_string(body, "source"),
        .level = level,
        .meta = parse_event_meta(body),
    };
}

ServerSwitchBody OutboundFrames::parse_server_switch(const Frame& frame) {
    require_frame_type(frame, "server_switch");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return ServerSwitchBody{
        .channel = require_non_empty_string(body, "channel"),
        .player = parse_player_identity(body),
        .from_server = require_non_empty_string(body, "fromServer"),
        .to_server = require_non_empty_string(body, "toServer"),
        .meta = parse_event_meta(body),
    };
}

StatusBody OutboundFrames::parse_status(const Frame& frame) {
    require_frame_type(frame, "status");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return StatusBody{
        .snapshot = parse_status_snapshot(body),
        .meta = parse_event_meta(body),
    };
}

ServerLifecycleBody OutboundFrames::parse_server_start(const Frame& frame) {
    require_frame_type(frame, "server_start");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return ServerLifecycleBody{.meta = parse_event_meta(body)};
}

ServerLifecycleBody OutboundFrames::parse_server_stop(const Frame& frame) {
    require_frame_type(frame, "server_stop");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return ServerLifecycleBody{.meta = parse_event_meta(body)};
}

BindingsUpdatedBody OutboundFrames::parse_bindings_updated(const Frame& frame) {
    require_frame_type(frame, "bindings_updated");
    frame.require_event_header();
    const auto& body = require_object(frame.body);
    return BindingsUpdatedBody{
        .channel_bindings = require_non_empty_string_array(body, "channelBindings"),
        .meta = parse_event_meta(body),
    };
}

CommandResultBody OutboundFrames::parse_command_result(const Frame& frame) {
    require_frame_type(frame, "command_result");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    if (!require_boolean(body, "ok")) {
        return parse_error_body(body);
    }

    auto output = optional_string_array(body, "output");
    const auto chunk_index = optional_non_negative_uint64(body, "chunkIndex");
    const auto total_chunks = optional_non_negative_uint64(body, "totalChunks");
    const auto is_final = optional_boolean(body, "isFinal");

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
    require_frame_type(frame, "query_result");
    frame.require_request_id();
    const auto& body = require_object(frame.body);
    if (!require_boolean(body, "ok")) {
        return parse_error_body(body);
    }

    const auto kind_str = require_non_empty_string(body, "kind");
    const auto kind = parse_query_kind(kind_str);
    if (!kind.has_value()) {
        throw FrameValidationException("query_result.kind 必须是 status、bindings 或 players：" +
                                       kind_str);
    }

    switch (*kind) {
    case QueryKind::Status: {
        const auto& data = require_object_field(body, "data");
        return QueryStatusOkBody{.data = parse_status_snapshot(data)};
    }
    case QueryKind::Bindings:
        return QueryBindingsOkBody{
            .data = require_non_empty_string_array(body, "data"),
        };
    case QueryKind::Players:
        return QueryPlayersOkBody{
            .data = require_non_empty_string_array(body, "data"),
        };
    }
    throw FrameValidationException("未知 query_result.kind：" + kind_str);
}

} // namespace kurobridge::purebe::core::protocol
