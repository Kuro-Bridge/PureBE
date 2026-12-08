#pragma once

#include "kurobridge/purebe/core/business/config.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::business {

// 首启配置引导工具：路径解析、默认注释模板落盘与非空 token 门禁。
class ConfigBootstrap {
  public:
    static constexpr std::string_view kConfigFileName = "config.jsonc";
    static constexpr std::string_view kLegacyConfigFileName = "config.json";
    static constexpr std::string_view kDefaultWsHost = "127.0.0.1";
    static constexpr std::uint16_t kDefaultWsPort = 25580;
    static constexpr std::string_view kDefaultWsPath = "/kurobridge";

    // config.jsonc 优先；缺失但存在旧版 config.json 时回退读取；两者皆缺返回 config.jsonc。
    [[nodiscard]] static std::filesystem::path
    resolve_config_file(const std::filesystem::path& data_dir);

    // 判断路径是否落在旧版 config.json 上。
    [[nodiscard]] static bool is_legacy_config(const std::filesystem::path& file_path);

    // 文件缺失时自动创建父目录并写出带简体中文注释的默认 config.jsonc（返回 true）；
    // 文件已存在时原样不动（返回 false）。目录或写入失败抛 ConfigException。
    [[nodiscard]] static bool ensure_config_file(const std::filesystem::path& file_path);

    // 生成带中文注释的默认配置 JSONC 文本（内含随机 32 位小写 hex token）。
    [[nodiscard]] static std::string default_config_jsonc();

    // 生成 32 位小写十六进制随机 token。
    [[nodiscard]] static std::string generate_random_token();

    // 启动前 token 门禁：空 token 抛 ConfigException 指路。
    static void require_token(const PureConfig& config, const std::filesystem::path& file_path);
};

} // namespace kurobridge::purebe::core::business
