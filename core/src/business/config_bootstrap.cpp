#include "kurobridge/purebe/core/business/config_bootstrap.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <random>
#include <sstream>
#include <string>

namespace kurobridge::purebe::core::business {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

} // namespace

std::filesystem::path ConfigBootstrap::resolve_config_file(const std::filesystem::path& data_dir) {
    const auto jsonc = data_dir / std::string(kConfigFileName);
    if (std::filesystem::exists(jsonc)) {
        return jsonc;
    }
    const auto legacy = data_dir / std::string(kLegacyConfigFileName);
    if (std::filesystem::exists(legacy)) {
        return legacy;
    }
    return jsonc;
}

bool ConfigBootstrap::is_legacy_config(const std::filesystem::path& file_path) {
    return file_path.filename().string() == kLegacyConfigFileName;
}

bool ConfigBootstrap::ensure_config_file(const std::filesystem::path& file_path) {
    std::error_code ec;
    if (std::filesystem::exists(file_path, ec)) {
        return false;
    }

    const auto parent = file_path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            throw ConfigException("配置目录创建失败：" + parent.string() + "（" + ec.message() +
                                  "）");
        }
    }

    const std::string content = default_config_jsonc();
    std::ofstream ofs(file_path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        throw ConfigException("配置文件创建失败：" + file_path.string());
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.flush();
    if (!ofs.good()) {
        throw ConfigException("配置文件写入失败：" + file_path.string());
    }
    return true;
}

std::string ConfigBootstrap::generate_random_token() {
    std::random_device rd;
    std::mt19937_64 gen((static_cast<std::uint64_t>(rd()) << 32U) ^
                        static_cast<std::uint64_t>(rd()));
    std::uniform_int_distribution<unsigned int> dist(0U, 255U);

    std::string token;
    token.reserve(32U);
    for (int i = 0; i < 16; ++i) {
        const auto byte = static_cast<std::uint8_t>(dist(gen));
        token.push_back(kHexDigits[(byte >> 4U) & 0x0FU]);
        token.push_back(kHexDigits[byte & 0x0FU]);
    }
    return token;
}

std::string ConfigBootstrap::default_config_jsonc() {
    const std::string token = generate_random_token();
    std::ostringstream oss;
    oss << "// PureBE 配置文件（JSONC：支持行注释、块注释与行尾逗号）\n"
        << "// "
           "可热更字段：channels、admins、commands、forward、display、whitelist、status、debug。\n"
        << "// 冷字段（修改后需重启 WS 监听生效）：server.id、token、ws.*。\n"
        << "{\n"
        << "    // 绑定频道列表（必填，可为空数组）：仅命中表内频道的消息双向互通，去重保序。\n"
        << "    // 例：\"channels\": [\"123456789\", \"987654321\"]\n"
        << "    \"channels\": [],\n"
        << "\n"
        << "    // WS 握手鉴权令牌：首启已自动生成随机 32 位十六进制值，对端须配置相同令牌。\n"
        << "    \"token\": \"" << token << "\",\n"
        << "\n"
        << "    // 群管理员映射：频道命中且用户 ID 在 users 内才放行；支持 allowedCommands / "
           "deniedCommands。\n"
        << "    \"admins\": [],\n"
        << "\n"
        << "    // 服务器标识：经 hello_ack.serverId 与事件信封上报给对端。\n"
        << "    \"server\": {\n"
        << "        \"id\": \"" << PureConfig::kDefaultServerId << "\"\n"
        << "    },\n"
        << "\n"
        << "    // WS 服务端监听配置（默认环回安全配置）。\n"
        << "    \"ws\": {\n"
        << "        \"host\": \"" << kDefaultWsHost << "\",\n"
        << "        \"port\": " << kDefaultWsPort << ",\n"
        << "        \"path\": \"" << kDefaultWsPath << "\",\n"
        << "        \"maxFrameSize\": 1048576,\n"
        << "        \"helloTimeoutMs\": 10000,\n"
        << "        \"idleTimeoutMs\": 30000,\n"
        << "        \"commandChunkThreshold\": 1500,\n"
        << "        \"tls\": {\n"
        << "            \"enabled\": false\n"
        << "        }\n"
        << "    },\n"
        << "\n"
        << "    // 转发策略与内容过滤（可热更）。\n"
        << "    \"forward\": {\n"
        << "        \"gameToPlatform\": true,\n"
        << "        \"platformToGame\": true,\n"
        << "        \"suppressLeaveOnKick\": true,\n"
        << "        \"kickLeaveDedupWindowMs\": " << ForwardConfig::kDefaultKickLeaveDedupWindowMs
        << ",\n"
        << "        \"events\": {\n"
        << "            \"chat\": true,\n"
        << "            \"join\": true,\n"
        << "            \"leave\": true,\n"
        << "            \"death\": true,\n"
        << "            \"advancement\": true,\n"
        << "            \"kick\": true,\n"
        << "            \"ban\": true,\n"
        << "            \"broadcast\": true,\n"
        << "            \"server_switch\": true,\n"
        << "            \"status\": true,\n"
        << "            \"server_start\": true,\n"
        << "            \"server_stop\": true\n"
        << "        },\n"
        << "        \"filter\": {\n"
        << "            \"keywords\": [],\n"
        << "            \"regexes\": []\n"
        << "        }\n"
        << "    },\n"
        << "\n"
        << "    // 细粒度命令权限（可热更）：denied 全局黑名单最高优先级。\n"
        << "    \"commands\": {\n"
        << "        \"publicAllowed\": [],\n"
        << "        \"denied\": [],\n"
        << "        \"groups\": []\n"
        << "    },\n"
        << "\n"
        << "    // 消息展示格式（可热更）：支持 {prefix}/{channel}/{sender}/{content} 与 & "
           "颜色码。\n"
        << "    \"display\": {\n"
        << "        \"prefix\": \"\",\n"
        << "        \"platformChatFormat\": \"" << FormatConfig::kDefaultPlatformChatFormat
        << "\",\n"
        << "        \"gameChatFormat\": \"" << FormatConfig::kDefaultGameChatFormat << "\",\n"
        << "        \"translateColorCodes\": true\n"
        << "    },\n"
        << "\n"
        << "    // 白名单自助绑定与审批流配置（可热更）。\n"
        << "    \"whitelist\": {\n"
        << "        \"enabled\": false,\n"
        << "        \"selfService\": false,\n"
        << "        \"requireApproval\": false,\n"
        << "        \"maxBindingsPerUser\": " << WhitelistConfig::kDefaultMaxBindingsPerUser
        << ",\n"
        << "        \"usernameRegex\": \"" << WhitelistConfig::kDefaultUsernameRegex << "\"\n"
        << "    },\n"
        << "\n"
        << "    // 状态上报与实时查询配置（可热更）。\n"
        << "    \"status\": {\n"
        << "        \"intervalSeconds\": " << StatusConfig::kDefaultIntervalSeconds << ",\n"
        << "        \"liveQuery\": true\n"
        << "    },\n"
        << "\n"
        << "    // 调试日志开关（可热更）。\n"
        << "    \"debug\": false\n"
        << "}\n";
    return oss.str();
}

void ConfigBootstrap::require_token(const PureConfig& config,
                                    const std::filesystem::path& file_path) {
    if (!config.token.empty()) {
        return;
    }
    throw ConfigException("token 未配置（缺失或为空串），拒绝启动 WS 监听：" + file_path.string() +
                          "；请在 token 字段设置非空令牌，对端须使用相同令牌。");
}

} // namespace kurobridge::purebe::core::business
