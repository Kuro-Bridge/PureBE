#include "frame_detail.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kurobridge::purebe::core::protocol {

namespace detail {

namespace {

constexpr std::size_t kMaxCapabilities = 64;
constexpr double kMaxSafeIntDouble =
    9007199254740991.0; // 2^53 - 1，对齐 JS Number.MAX_SAFE_INTEGER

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

} // namespace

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

const nlohmann::json& require_object(const nlohmann::json& node, std::string_view label) {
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

const nlohmann::json& require_object_field(const nlohmann::json& obj, std::string_view field) {
    const auto* node = find_field(obj, field);
    if (node == nullptr || !node->is_object()) {
        throw FrameValidationException(std::string(field) + " 必须是 JSON object");
    }
    return *node;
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

} // namespace detail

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
    return detail::is_snake_case(value);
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
        } else if (!detail::is_hex_digit(value[i])) {
            return false;
        }
    }
    return true;
}

bool FrameCodec::is_valid_error_code(std::string_view value) noexcept {
    return detail::is_upper_snake_case(value);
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

    const auto* header_ptr = detail::find_field(root, "header");
    if (header_ptr == nullptr || !header_ptr->is_object()) {
        throw WireFormatException("header 缺失或不是 object");
    }

    const auto* type_ptr = detail::find_field(*header_ptr, "type");
    if (type_ptr == nullptr || !type_ptr->is_string()) {
        throw WireFormatException("header.type 必须是字符串");
    }

    const auto& type = type_ptr->get_ref<const std::string&>();
    if (!is_valid_type_name(type)) {
        throw WireFormatException("header.type 必须是小写 snake_case：" + type);
    }

    std::optional<std::string> id;
    const auto* id_ptr = detail::find_field(*header_ptr, "id");
    if (id_ptr != nullptr) {
        if (!id_ptr->is_string() || !is_valid_uuid(id_ptr->get_ref<const std::string&>())) {
            throw WireFormatException("header.id 存在时必须是 canonical UUID");
        }
        id = id_ptr->get<std::string>();
    }

    const auto* body_ptr = detail::find_field(root, "body");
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

} // namespace kurobridge::purebe::core::protocol
