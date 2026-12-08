#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace kurobridge::purebe::core::protocol {

// 线协议顶层帧结构骨架（后续接入 nlohmann/json 与完整 schema 校验）。
struct FrameEnvelope {
    std::string type;
    std::optional<std::string> id;
    std::uint64_t timestamp_ms = 0;
    std::string payload_json;
};

// 基础帧完整性校验（骨架阶段仅校验必填字段）。
[[nodiscard]] bool is_valid_envelope(const FrameEnvelope& envelope) noexcept;

} // namespace kurobridge::purebe::core::protocol
