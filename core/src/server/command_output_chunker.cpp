#include "kurobridge/purebe/core/server/command_output_chunker.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace kurobridge::purebe::core::server {

namespace {

bool is_utf8_continuation_byte(unsigned char byte) noexcept {
    return (byte & 0xC0U) == 0x80U;
}

bool is_already_chunked(const protocol::CommandResultOkBody& ok) noexcept {
    return ok.chunk_index.has_value() || ok.total_chunks.has_value() || ok.is_final.has_value();
}

std::size_t rendered_byte_length(const std::vector<std::string>& lines) noexcept {
    std::size_t total = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        total += lines[i].size();
        if (i > 0) {
            total += 1; // '\n'
        }
    }
    return total;
}

// 按字节阈值切分超长单行，确保切分点始终落在 UTF-8 码点边界上。
std::vector<std::string> split_long_line_utf8(std::string_view line, std::size_t max_bytes) {
    std::vector<std::string> slices;
    std::size_t offset = 0;
    const std::size_t length = line.size();

    while (offset < length) {
        std::size_t end = std::min(offset + max_bytes, length);

        // 若截断位置指向 UTF-8 续字节（10xxxxxx），向左回退至该多字节字符的起始字节之前。
        if (end < length && is_utf8_continuation_byte(static_cast<unsigned char>(line[end]))) {
            std::size_t back = end;
            while (back > offset &&
                   is_utf8_continuation_byte(static_cast<unsigned char>(line[back]))) {
                --back;
            }
            if (back > offset) {
                end = back;
            } else {
                // 单个多字节 UTF-8 字符长度超过 max_bytes 时，推进至该字符完整末尾，避免死循环。
                while (end < length &&
                       is_utf8_continuation_byte(static_cast<unsigned char>(line[end]))) {
                    ++end;
                }
            }
        }

        slices.emplace_back(line.substr(offset, end - offset));
        offset = end;
    }

    return slices;
}

} // namespace

std::vector<protocol::CommandResultBody>
CommandOutputChunker::chunk_if_needed(const protocol::CommandResultBody& body,
                                      std::size_t threshold) {
    if (!std::holds_alternative<protocol::CommandResultOkBody>(body) || threshold == 0) {
        return {body};
    }

    const auto& ok = std::get<protocol::CommandResultOkBody>(body);
    if (is_already_chunked(ok) || !ok.output.has_value() || ok.output->empty()) {
        return {body};
    }

    const auto& lines = *ok.output;
    if (rendered_byte_length(lines) <= threshold) {
        return {body};
    }

    std::vector<std::vector<std::string>> buckets;
    std::vector<std::string> current;
    std::size_t current_len = 0;

    for (const auto& line : lines) {
        if (line.size() > threshold) {
            if (!current.empty()) {
                buckets.push_back(std::move(current));
                current.clear();
                current_len = 0;
            }
            for (auto& slice : split_long_line_utf8(line, threshold)) {
                buckets.push_back({std::move(slice)});
            }
            continue;
        }

        std::size_t additional = current.empty() ? line.size() : line.size() + 1;
        if (!current.empty() && current_len + additional > threshold) {
            buckets.push_back(std::move(current));
            current.clear();
            current_len = 0;
            additional = line.size();
        }
        current.push_back(line);
        current_len += additional;
    }

    if (!current.empty()) {
        buckets.push_back(std::move(current));
    }

    if (buckets.size() <= 1) {
        return {body};
    }

    const auto total = static_cast<std::uint64_t>(buckets.size());
    std::vector<protocol::CommandResultBody> chunks;
    chunks.reserve(buckets.size());
    for (std::size_t i = 0; i < buckets.size(); ++i) {
        protocol::CommandResultOkBody chunk_body{};
        chunk_body.output = std::move(buckets[i]);
        chunk_body.chunk_index = static_cast<std::uint64_t>(i);
        chunk_body.total_chunks = total;
        chunk_body.is_final = (i + 1 == buckets.size());
        chunks.emplace_back(std::move(chunk_body));
    }
    return chunks;
}

} // namespace kurobridge::purebe::core::server
