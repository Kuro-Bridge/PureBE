#include "kurobridge/purebe/core/business/config_loader.hpp"

#include "config_sections.hpp"

#include <fstream>
#include <sstream>
#include <string>

namespace kurobridge::purebe::core::business {

PureConfig ConfigLoader::parse(std::string_view jsonc_text) {
    const std::string clean_json = strip_jsonc(jsonc_text);
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(clean_json);
    } catch (const nlohmann::json::parse_error& ex) {
        throw ConfigException(std::string("配置文件 JSONC 解析失败：") + ex.what());
    }
    return parse_json(root);
}

PureConfig ConfigLoader::parse_json(const nlohmann::json& root) {
    if (!root.is_object()) {
        throw ConfigException("配置根节点必须是 JSON 对象");
    }

    PureConfig config{};
    config.channels = detail::parse_non_empty_string_array(detail::find_field(root, "channels"),
                                                           "channels", true);

    if (const auto* token_node = detail::find_field(root, "token");
        token_node != nullptr && !token_node->is_null()) {
        if (!token_node->is_string()) {
            throw ConfigException("token 必须是字符串");
        }
        config.token = token_node->get<std::string>();
    }

    config.server_id = detail::parse_server_id(root);
    config.ws = detail::parse_ws(detail::find_field(root, "ws"));
    config.ws.session.server_id = config.server_id;
    config.ws.session.token = config.token;

    // 支持 PureJE 标准的 admins + commands，也兼容合并写法 admin 对象。
    config.admins = detail::parse_admins_array(detail::find_field(root, "admins"), "admins");
    config.commands = detail::parse_commands(detail::find_field(root, "commands"), "commands");

    if (const auto* admin_node = detail::find_field(root, "admin");
        admin_node != nullptr && !admin_node->is_null()) {
        if (!admin_node->is_object()) {
            throw ConfigException("admin 必须是对象");
        }
        if (config.admins.empty()) {
            config.admins = detail::parse_admins_array(
                detail::find_field(*admin_node, "channels", "admins"), "admin.channels");
        }
        const auto merged = detail::parse_commands(admin_node, "admin");
        if (config.commands.public_allowed.empty()) {
            config.commands.public_allowed = merged.public_allowed;
        }
        if (config.commands.denied.empty()) {
            config.commands.denied = merged.denied;
        }
        if (config.commands.groups.empty()) {
            config.commands.groups = merged.groups;
        }
    }

    config.forward = detail::parse_forward(detail::find_field(root, "forward"));
    config.format = detail::parse_format(root);
    config.whitelist = detail::parse_whitelist(detail::find_field(root, "whitelist"));
    config.status = detail::parse_status(detail::find_field(root, "status"));
    config.debug = detail::parse_optional_bool(detail::find_field(root, "debug"), "debug", false);

    return config;
}

PureConfig ConfigLoader::load_file(const std::filesystem::path& file_path) {
    std::ifstream ifs(file_path, std::ios::in | std::ios::binary);
    if (!ifs.is_open()) {
        throw ConfigException("无法读取配置文件：" + file_path.string());
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (ifs.bad()) {
        throw ConfigException("读取配置文件发生 I/O 错误：" + file_path.string());
    }
    return parse(oss.str());
}

} // namespace kurobridge::purebe::core::business
