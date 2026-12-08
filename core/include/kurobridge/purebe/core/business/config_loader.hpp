#pragma once

#include "kurobridge/purebe/core/business/config.hpp"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::business {

// JSONC 配置解析与严格校验器。
// 支持行注释（//）、块注释（/* */）与对象/数组尾逗号，同时完整保护字符串字面量内的注释符号。
class ConfigLoader {
  public:
    // 剥离 JSONC 中的注释与尾逗号，返回标准 JSON 文本；未闭合块注释或非法字符串时抛
    // ConfigException。
    [[nodiscard]] static std::string strip_jsonc(std::string_view input);

    // 解析 JSONC 文本并做完整字段与范围校验；失败抛 ConfigException。
    [[nodiscard]] static PureConfig parse(std::string_view jsonc_text);

    // 解析已反序列化的 JSON 根节点；失败抛 ConfigException。
    [[nodiscard]] static PureConfig parse_json(const nlohmann::json& root);

    // 从磁盘读取 UTF-8 配置文件（兼容 UTF-8 BOM）并解析；读盘或校验失败抛 ConfigException。
    [[nodiscard]] static PureConfig load_file(const std::filesystem::path& file_path);
};

} // namespace kurobridge::purebe::core::business
