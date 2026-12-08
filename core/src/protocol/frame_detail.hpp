#pragma once

#include "kurobridge/purebe/core/protocol/frame.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::protocol::detail {

[[nodiscard]] bool is_hex_digit(char ch) noexcept;
[[nodiscard]] bool is_snake_case(std::string_view value) noexcept;
[[nodiscard]] bool is_upper_snake_case(std::string_view value) noexcept;

void require_frame_type(const Frame& frame, std::string_view expected);

[[nodiscard]] const nlohmann::json& require_object(const nlohmann::json& node,
                                                   std::string_view label = "body");
[[nodiscard]] const nlohmann::json* find_field(const nlohmann::json& obj, std::string_view field);
[[nodiscard]] const nlohmann::json& require_object_field(const nlohmann::json& obj,
                                                         std::string_view field);

[[nodiscard]] std::string require_non_empty_string(const nlohmann::json& obj,
                                                   std::string_view field);
[[nodiscard]] std::string require_string(const nlohmann::json& obj, std::string_view field);
[[nodiscard]] std::optional<std::string> optional_non_empty_string(const nlohmann::json& obj,
                                                                   std::string_view field);

[[nodiscard]] std::uint64_t require_non_negative_uint64(const nlohmann::json& obj,
                                                        std::string_view field);
[[nodiscard]] std::optional<std::uint64_t> optional_non_negative_uint64(const nlohmann::json& obj,
                                                                        std::string_view field);
[[nodiscard]] double require_non_negative_double(const nlohmann::json& obj, std::string_view field);

[[nodiscard]] bool require_boolean(const nlohmann::json& obj, std::string_view field);
[[nodiscard]] std::optional<bool> optional_boolean(const nlohmann::json& obj,
                                                   std::string_view field);

[[nodiscard]] std::string require_semver(const nlohmann::json& obj, std::string_view field);
[[nodiscard]] std::optional<std::string> optional_player_uuid(const nlohmann::json& obj,
                                                              std::string_view field);
[[nodiscard]] std::optional<std::string> optional_error_code(const nlohmann::json& obj,
                                                             std::string_view field);
[[nodiscard]] std::optional<std::vector<std::string>>
optional_capabilities(const nlohmann::json& obj, std::string_view field);

[[nodiscard]] std::vector<std::string> require_non_empty_string_array(const nlohmann::json& obj,
                                                                      std::string_view field);
[[nodiscard]] std::optional<std::vector<std::string>>
optional_non_empty_string_array(const nlohmann::json& obj, std::string_view field);
[[nodiscard]] std::optional<std::vector<std::string>>
optional_string_array(const nlohmann::json& obj, std::string_view field);

[[nodiscard]] EventEnvelopeMeta parse_event_meta(const nlohmann::json& body);
[[nodiscard]] PlayerIdentity parse_player_identity(const nlohmann::json& body);
[[nodiscard]] StatusSnapshot parse_status_snapshot(const nlohmann::json& obj);
[[nodiscard]] ErrorBody parse_error_body(const nlohmann::json& body);

void write_event_meta(nlohmann::json& obj, const EventEnvelopeMeta& meta);
void write_player_identity(nlohmann::json& obj, const PlayerIdentity& player);

} // namespace kurobridge::purebe::core::protocol::detail
