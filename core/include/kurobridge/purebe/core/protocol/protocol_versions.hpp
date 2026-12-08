#pragma once

#include <charconv>
#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::protocol {

// 语义化版本三元组（主.次.补丁，非负整数）。
struct SemVer {
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;

    [[nodiscard]] auto operator<=>(const SemVer&) const noexcept = default;
};

// 与姊妹仓 Protocol（@kuro-bridge/protocol）保持一致的协议版本常量。
// 协议升级时同步更新此处常量，并执行 `mise run fixtures` 刷新金样本。
struct ProtocolVersions {
    static constexpr std::uint32_t kMajor = 1;
    static constexpr std::uint32_t kMinor = 0;
    static constexpr std::uint32_t kPatch = 0;

    static constexpr std::string_view kProtocolName = "kurobridge-ws";
    static constexpr std::string_view kProtocolVersion = "1.0.0";
    static constexpr std::string_view kWsSubprotocol = "kurobridge-ws.v1";

    // 已知握手能力标识（1.0.0：hello / hello_ack 能力协商）。
    static constexpr std::string_view kCapabilityCommandStreaming = "command_streaming";

    // 由协议版本机械推导金样本目录名（例如 1.0.0 -> "v1.0"）。
    [[nodiscard]] static std::string fixture_dir_name() {
        return "v" + std::to_string(kMajor) + "." + std::to_string(kMinor);
    }
};

// 协议版本解析与兼容判定（对齐 Protocol src/meta.ts 的 isProtocolVersionCompatible）。
struct VersionCompat {
    // 严格解析 "主.次.补丁" 纯数字三元组；格式非法或溢出 uint32_t 时返回 std::nullopt。
    [[nodiscard]] static std::optional<SemVer> parse(std::string_view version) noexcept {
        const auto dot1 = version.find('.');
        if (dot1 == std::string_view::npos || dot1 == 0) {
            return std::nullopt;
        }
        const auto dot2 = version.find('.', dot1 + 1);
        if (dot2 == std::string_view::npos || dot2 == dot1 + 1 || dot2 + 1 >= version.size()) {
            return std::nullopt;
        }
        if (version.find('.', dot2 + 1) != std::string_view::npos) {
            return std::nullopt;
        }

        const auto major = parse_uint32_digits(version.substr(0, dot1));
        const auto minor = parse_uint32_digits(version.substr(dot1 + 1, dot2 - dot1 - 1));
        const auto patch = parse_uint32_digits(version.substr(dot2 + 1));
        if (!major.has_value() || !minor.has_value() || !patch.has_value()) {
            return std::nullopt;
        }
        return SemVer{*major, *minor, *patch};
    }

    // 主版本号相同即兼容（次/补丁位自由浮动）；任一侧不满足语义化三元组格式则不兼容。
    [[nodiscard]] static bool
    is_compatible(std::string_view peer_version,
                  std::string_view server_version = ProtocolVersions::kProtocolVersion) noexcept {
        const auto peer = parse(peer_version);
        const auto server = parse(server_version);
        return peer.has_value() && server.has_value() && peer->major == server->major;
    }

  private:
    [[nodiscard]] static std::optional<std::uint32_t>
    parse_uint32_digits(std::string_view segment) noexcept {
        if (segment.empty()) {
            return std::nullopt;
        }
        for (const char ch : segment) {
            if (ch < '0' || ch > '9') {
                return std::nullopt;
            }
        }
        std::uint32_t value = 0;
        const auto* begin = segment.data();
        const auto* end = segment.data() + segment.size();
        const auto [ptr, ec] = std::from_chars(begin, end, value, 10);
        if (ec != std::errc{} || ptr != end) {
            return std::nullopt;
        }
        return value;
    }
};

} // namespace kurobridge::purebe::core::protocol
