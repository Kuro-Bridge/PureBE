#include "kurobridge/purebe/core/business/config_loader.hpp"

#include <cstddef>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::business {

namespace {

std::string strip_comments(std::string_view input) {
    std::string out;
    out.reserve(input.size());

    bool in_string = false;
    bool escaped = false;
    std::size_t i = 0;
    const std::size_t n = input.size();

    while (i < n) {
        const char ch = input[i];
        if (in_string) {
            out.push_back(ch);
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            ++i;
            continue;
        }

        if (ch == '"') {
            in_string = true;
            out.push_back(ch);
            ++i;
            continue;
        }

        if (ch == '/' && i + 1U < n) {
            const char next = input[i + 1U];
            if (next == '/') {
                i += 2U;
                while (i < n && input[i] != '\n' && input[i] != '\r') {
                    ++i;
                }
                continue;
            }
            if (next == '*') {
                i += 2U;
                bool closed = false;
                while (i + 1U < n) {
                    if (input[i] == '*' && input[i + 1U] == '/') {
                        i += 2U;
                        closed = true;
                        break;
                    }
                    if (input[i] == '\n') {
                        out.push_back('\n');
                    }
                    ++i;
                }
                if (!closed) {
                    throw ConfigException("JSONC 存在未闭合的块注释 /*");
                }
                continue;
            }
        }

        out.push_back(ch);
        ++i;
    }

    return out;
}

std::string strip_trailing_commas(std::string_view input) {
    std::string out;
    out.reserve(input.size());

    bool in_string = false;
    bool escaped = false;
    const std::size_t n = input.size();

    for (std::size_t i = 0; i < n; ++i) {
        const char ch = input[i];
        if (in_string) {
            out.push_back(ch);
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }

        if (ch == '"') {
            in_string = true;
            out.push_back(ch);
            continue;
        }

        if (ch == ',') {
            std::size_t j = i + 1U;
            while (j < n &&
                   (input[j] == ' ' || input[j] == '\t' || input[j] == '\n' || input[j] == '\r')) {
                ++j;
            }
            if (j < n && (input[j] == '}' || input[j] == ']')) {
                // 跳过尾逗号。
                continue;
            }
        }

        out.push_back(ch);
    }

    return out;
}

} // namespace

std::string ConfigLoader::strip_jsonc(std::string_view input) {
    // 剥离可选 UTF-8 BOM。
    if (input.size() >= 3U && static_cast<unsigned char>(input[0]) == 0xEFU &&
        static_cast<unsigned char>(input[1]) == 0xBBU &&
        static_cast<unsigned char>(input[2]) == 0xBFU) {
        input.remove_prefix(3U);
    }
    const std::string without_comments = strip_comments(input);
    return strip_trailing_commas(without_comments);
}

} // namespace kurobridge::purebe::core::business
