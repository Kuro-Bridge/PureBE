#pragma once

#include "kurobridge/purebe/core/business/config_loader.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::business::detail {

[[nodiscard]] const nlohmann::json* find_field(const nlohmann::json& obj, std::string_view primary,
                                               std::string_view alias = {});

[[nodiscard]] bool parse_optional_bool(const nlohmann::json* node, std::string_view field,
                                       bool default_value);

[[nodiscard]] std::vector<std::string>
parse_non_empty_string_array(const nlohmann::json* node, std::string_view field, bool required);

[[nodiscard]] std::string parse_server_id(const nlohmann::json& root);
[[nodiscard]] server::WsServerConfig parse_ws(const nlohmann::json* node);
[[nodiscard]] std::vector<AdminMapping> parse_admins_array(const nlohmann::json* node,
                                                           std::string_view field);
[[nodiscard]] CommandPolicyConfig parse_commands(const nlohmann::json* node,
                                                 std::string_view field);
[[nodiscard]] ForwardConfig parse_forward(const nlohmann::json* node);
[[nodiscard]] FormatConfig parse_format(const nlohmann::json& root);
[[nodiscard]] WhitelistConfig parse_whitelist(const nlohmann::json* node);
[[nodiscard]] StatusConfig parse_status(const nlohmann::json* node);

} // namespace kurobridge::purebe::core::business::detail
