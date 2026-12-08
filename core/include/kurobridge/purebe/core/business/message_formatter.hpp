#pragma once

#include "kurobridge/purebe/core/business/config.hpp"
#include "kurobridge/purebe/core/protocol/messages.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kurobridge::purebe::core::business {

// 安全的单遍扫描占位符消息格式化器。
// 仅对模板与前缀执行 '&' / '&#RRGGBB'
// 颜色码转换，绝不转换用户输入（防颜色码注入与占位符二次展开）。
class MessageFormatter {
  public:
    explicit MessageFormatter(FormatConfig config = {});

    [[nodiscard]] std::string format_platform_chat(const protocol::PlatformChatBody& body) const;

    [[nodiscard]] std::string format_platform_chat(std::string_view channel,
                                                   std::string_view sender,
                                                   std::string_view content) const;

    [[nodiscard]] std::string format_game_chat(std::string_view player, std::string_view content,
                                               std::string_view server = {}) const;

    // 通用安全单遍占位符替换（键名不含花括号，例如 "sender" 匹配 "{sender}"）。
    [[nodiscard]] static std::string
    format_template(std::string_view tmpl,
                    const std::vector<std::pair<std::string_view, std::string_view>>& variables);

    // 转换 Minecraft '&' 颜色码与 '&#RRGGBB' 十六进制色为 UTF-8 '§' 序列。
    [[nodiscard]] static std::string translate_color_codes(std::string_view input);

  private:
    std::string rendered_prefix_;
    std::string rendered_platform_template_;
    std::string rendered_game_template_;
};

} // namespace kurobridge::purebe::core::business
