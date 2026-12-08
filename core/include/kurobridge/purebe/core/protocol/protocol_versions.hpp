#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::protocol {

// 与姊妹仓 Protocol（@kuro-bridge/protocol）保持一致的协议版本常量。
// 协议升级时同步更新此处常量，并执行 `mise run fixtures` 刷新金样本。
struct ProtocolVersions {
    static constexpr std::uint32_t kMajor = 1;
    static constexpr std::uint32_t kMinor = 0;
    static constexpr std::uint32_t kPatch = 0;

    static constexpr std::string_view kProtocolName = "kurobridge-ws";
    static constexpr std::string_view kProtocolVersion = "1.0.0";

    // 由协议版本机械推导金样本目录名（例如 1.0.0 -> "v1.0"）。
    [[nodiscard]] static std::string fixture_dir_name() {
        return "v" + std::to_string(kMajor) + "." + std::to_string(kMinor);
    }
};

} // namespace kurobridge::purebe::core::protocol
