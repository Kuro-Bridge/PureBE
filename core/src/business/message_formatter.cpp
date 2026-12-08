#include "kurobridge/purebe/core/business/message_formatter.hpp"

#include <cctype>

namespace kurobridge::purebe::core::business {

namespace {

// UTF-8 编码的 Minecraft 格式符 '§'（U+00A7）。
constexpr std::string_view kSectionSignUtf8 = "\xC2\xA7";

bool is_hex_digit(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

bool is_hex6(std::string_view s, std::size_t offset) noexcept {
    if (offset + 6U > s.size()) {
        return false;
    }
    for (std::size_t k = 0; k < 6U; ++k) {
        if (!is_hex_digit(s[offset + k])) {
            return false;
        }
    }
    return true;
}

bool is_legacy_color_code(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F') ||
           (ch >= 'k' && ch <= 'o') || (ch >= 'K' && ch <= 'O') || ch == 'r' || ch == 'R';
}

} // namespace

MessageFormatter::MessageFormatter(FormatConfig config) {
    const std::string& raw_p2g = config.platform_chat_format.empty()
                                     ? std::string(FormatConfig::kDefaultPlatformChatFormat)
                                     : config.platform_chat_format;
    const std::string& raw_g2p = config.game_chat_format.empty()
                                     ? std::string(FormatConfig::kDefaultGameChatFormat)
                                     : config.game_chat_format;

    if (config.translate_color_codes) {
        rendered_prefix_ = translate_color_codes(config.prefix);
        rendered_platform_template_ = translate_color_codes(raw_p2g);
    } else {
        rendered_prefix_ = config.prefix;
        rendered_platform_template_ = raw_p2g;
    }
    rendered_game_template_ = raw_g2p;
}

std::string MessageFormatter::format_platform_chat(const protocol::PlatformChatBody& body) const {
    return format_platform_chat(body.channel, body.sender, body.content);
}

std::string MessageFormatter::format_platform_chat(std::string_view channel,
                                                   std::string_view sender,
                                                   std::string_view content) const {
    return format_template(rendered_platform_template_, {
                                                            {"prefix", rendered_prefix_},
                                                            {"channel", channel},
                                                            {"sender", sender},
                                                            {"content", content},
                                                            {"message", content},
                                                        });
}

std::string MessageFormatter::format_game_chat(std::string_view player, std::string_view content,
                                               std::string_view server) const {
    return format_template(rendered_game_template_, {
                                                        {"player", player},
                                                        {"sender", player},
                                                        {"content", content},
                                                        {"message", content},
                                                        {"server", server},
                                                    });
}

std::string MessageFormatter::format_template(
    std::string_view tmpl,
    const std::vector<std::pair<std::string_view, std::string_view>>& variables) {
    std::string out;
    out.reserve(tmpl.size() + 32U);

    std::size_t i = 0;
    const std::size_t n = tmpl.size();
    while (i < n) {
        if (tmpl[i] == '{') {
            const std::size_t close = tmpl.find('}', i + 1U);
            if (close != std::string_view::npos) {
                const std::string_view key = tmpl.substr(i + 1U, close - i - 1U);
                bool replaced = false;
                for (const auto& [var_key, var_value] : variables) {
                    if (key == var_key) {
                        out.append(var_value);
                        i = close + 1U;
                        replaced = true;
                        break;
                    }
                }
                if (replaced) {
                    continue;
                }
            }
        }
        out.push_back(tmpl[i]);
        ++i;
    }

    return out;
}

std::string MessageFormatter::translate_color_codes(std::string_view input) {
    if (input.empty() || input.find('&') == std::string_view::npos) {
        return std::string(input);
    }

    std::string out;
    out.reserve(input.size() + 16U);

    std::size_t i = 0;
    const std::size_t n = input.size();
    while (i < n) {
        if (input[i] == '&' && i + 1U < n) {
            const char next = input[i + 1U];
            if (next == '#' && is_hex6(input, i + 2U)) {
                out.append(kSectionSignUtf8);
                out.push_back('x');
                for (std::size_t k = 0; k < 6U; ++k) {
                    out.append(kSectionSignUtf8);
                    out.push_back(static_cast<char>(
                        std::tolower(static_cast<unsigned char>(input[i + 2U + k]))));
                }
                i += 8U;
                continue;
            }
            if (is_legacy_color_code(next)) {
                out.append(kSectionSignUtf8);
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(next))));
                i += 2U;
                continue;
            }
        }
        out.push_back(input[i]);
        ++i;
    }

    return out;
}

} // namespace kurobridge::purebe::core::business
