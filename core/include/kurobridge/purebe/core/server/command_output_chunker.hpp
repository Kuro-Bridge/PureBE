#pragma once

#include "kurobridge/purebe/core/protocol/messages.hpp"

#include <cstddef>
#include <vector>

namespace kurobridge::purebe::core::server {

// 长命令输出自动分段器：
// - 错误结果、已分段结果、空输出、threshold == 0 或总字节数（行间按 '\n' 计）<= threshold 时，
//   原样单帧返回（不附带 chunk_index / total_chunks / is_final，保持向后兼容）。
// - 超过阈值时优先按行切分；单行超阈值时按 UTF-8 码点边界安全切片，绝不撕裂多字节序列，
//   产出 N 帧：chunk_index = 0..N-1、total_chunks = N、is_final = (i == N - 1)。
class CommandOutputChunker {
  public:
    [[nodiscard]] static std::vector<protocol::CommandResultBody>
    chunk_if_needed(const protocol::CommandResultBody& body, std::size_t threshold);
};

} // namespace kurobridge::purebe::core::server
