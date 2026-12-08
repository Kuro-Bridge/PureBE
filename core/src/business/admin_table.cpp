#include "kurobridge/purebe/core/business/admin_table.hpp"

#include <cctype>
#include <string>

namespace kurobridge::purebe::core::business {

namespace {

std::string to_lower_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string_view trim_view(std::string_view text) {
    std::size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0) {
        ++start;
    }
    std::size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1U])) != 0) {
        --end;
    }
    return text.substr(start, end - start);
}

std::regex compile_wildcard_regex(std::string_view wildcard) {
    std::string expr;
    expr.reserve(wildcard.size() * 2U + 4U);
    expr.push_back('^');
    for (const char ch : wildcard) {
        if (ch == '*') {
            expr += ".*";
        } else if (ch == '?') {
            expr.push_back('.');
        } else {
            constexpr std::string_view kMeta = R"(\[]{}()^$.|+?)";
            if (kMeta.find(ch) != std::string_view::npos) {
                expr.push_back('\\');
            }
            expr.push_back(ch);
        }
    }
    expr.push_back('$');
    return std::regex(expr, std::regex::ECMAScript | std::regex::icase);
}

} // namespace

AdminTable::AdminTable(const std::vector<AdminMapping>& admins, const CommandPolicyConfig& policy) {
    for (const auto& mapping : admins) {
        if (admins_by_channel_.find(mapping.channel) != admins_by_channel_.end()) {
            continue;
        }
        CompiledAdminEntry entry{
            .users = std::unordered_set<std::string>(mapping.users.begin(), mapping.users.end()),
            .allowed = compile_rules(mapping.allowed_commands),
            .denied = compile_rules(mapping.denied_commands),
        };
        admins_by_channel_.emplace(mapping.channel, std::move(entry));
    }

    groups_.reserve(policy.groups.size());
    for (const auto& group : policy.groups) {
        groups_.push_back(CompiledGroup{
            .channels =
                std::unordered_set<std::string>(group.channels.begin(), group.channels.end()),
            .users = std::unordered_set<std::string>(group.users.begin(), group.users.end()),
            .allowed = compile_rules(group.allowed_commands),
            .denied = compile_rules(group.denied_commands),
        });
    }

    public_allowed_ = compile_rules(policy.public_allowed);
    global_denied_ = compile_rules(policy.denied);
}

bool AdminTable::is_admin(std::string_view channel, std::string_view user_id) const {
    if (channel.empty() || user_id.empty()) {
        return false;
    }
    const auto it = admins_by_channel_.find(std::string(channel));
    if (it == admins_by_channel_.end()) {
        return false;
    }
    return it->second.users.find(std::string(user_id)) != it->second.users.end();
}

bool AdminTable::is_privileged(std::string_view channel, std::string_view user_id) const {
    if (is_admin(channel, user_id)) {
        return true;
    }
    if (channel.empty() || user_id.empty()) {
        return false;
    }
    for (const auto& group : groups_) {
        if (group.matches_user(channel, user_id)) {
            return true;
        }
    }
    return false;
}

bool AdminTable::can_execute(std::string_view channel, std::string_view user_id,
                             std::string_view command, bool channel_bound) const {
    const std::string normalized = normalize_command(command);
    if (normalized.empty()) {
        return false;
    }

    // 1. 全局黑名单最高优先级。
    if (matches_any(global_denied_, normalized)) {
        return false;
    }

    // 2. 频道管理员映射。
    if (!channel.empty() && !user_id.empty()) {
        if (const auto it = admins_by_channel_.find(std::string(channel));
            it != admins_by_channel_.end() &&
            it->second.users.find(std::string(user_id)) != it->second.users.end()) {
            if (matches_any(it->second.denied, normalized)) {
                return false;
            }
            if (it->second.allowed.empty() || matches_any(it->second.allowed, normalized)) {
                return true;
            }
        }

        // 3. 命名权限组。
        bool group_allowed = false;
        for (const auto& group : groups_) {
            if (!group.matches_user(channel, user_id)) {
                continue;
            }
            if (matches_any(group.denied, normalized)) {
                return false;
            }
            if (group.allowed.empty() || matches_any(group.allowed, normalized)) {
                group_allowed = true;
            }
        }
        if (group_allowed) {
            return true;
        }
    }

    // 4. 普通群友安全命令白名单（仅绑定频道生效）。
    return channel_bound && matches_any(public_allowed_, normalized);
}

std::string AdminTable::normalize_command(std::string_view command) {
    std::string_view view = trim_view(command);
    while (!view.empty() && view.front() == '/') {
        view.remove_prefix(1U);
        view = trim_view(view);
    }
    return std::string(view);
}

bool AdminTable::CompiledRule::matches(std::string_view normalized_command) const {
    if (kind == Kind::Regex) {
        const std::string cmd_str(normalized_command);
        return std::regex_search(cmd_str, pattern);
    }
    if (kind == Kind::Wildcard) {
        const std::string cmd_str(normalized_command);
        return std::regex_match(cmd_str, pattern);
    }
    if (prefix_lower.empty()) {
        return false;
    }
    const std::string cmd_lower = to_lower_ascii(normalized_command);
    if (cmd_lower == prefix_lower) {
        return true;
    }
    return cmd_lower.size() > prefix_lower.size() &&
           cmd_lower.compare(0, prefix_lower.size(), prefix_lower) == 0 &&
           cmd_lower[prefix_lower.size()] == ' ';
}

AdminTable::CompiledRule AdminTable::CompiledRule::compile(std::string_view raw_rule) {
    const std::string_view trimmed = trim_view(raw_rule);
    constexpr std::string_view kRegexPrefix = "regex:";
    if (trimmed.size() > kRegexPrefix.size() &&
        trimmed.substr(0, kRegexPrefix.size()) == kRegexPrefix) {
        const std::string_view expr = trimmed.substr(kRegexPrefix.size());
        CompiledRule rule{};
        rule.kind = Kind::Regex;
        rule.pattern =
            std::regex(expr.begin(), expr.end(), std::regex::ECMAScript | std::regex::icase);
        return rule;
    }

    const std::string normalized = normalize_command(trimmed);
    if (normalized.find('*') != std::string::npos || normalized.find('?') != std::string::npos) {
        CompiledRule rule{};
        rule.kind = Kind::Wildcard;
        rule.pattern = compile_wildcard_regex(normalized);
        return rule;
    }

    CompiledRule rule{};
    rule.kind = Kind::Prefix;
    rule.prefix_lower = to_lower_ascii(normalized);
    return rule;
}

bool AdminTable::CompiledGroup::matches_user(std::string_view channel,
                                             std::string_view user_id) const {
    if (users.find(std::string(user_id)) == users.end()) {
        return false;
    }
    return channels.empty() || channels.find(std::string(channel)) != channels.end();
}

std::vector<AdminTable::CompiledRule>
AdminTable::compile_rules(const std::vector<std::string>& raw_rules) {
    std::vector<CompiledRule> compiled;
    compiled.reserve(raw_rules.size());
    for (const auto& raw : raw_rules) {
        const std::string_view trimmed = trim_view(raw);
        if (!trimmed.empty()) {
            compiled.push_back(CompiledRule::compile(trimmed));
        }
    }
    return compiled;
}

bool AdminTable::matches_any(const std::vector<CompiledRule>& rules,
                             std::string_view normalized_command) {
    for (const auto& rule : rules) {
        if (rule.matches(normalized_command)) {
            return true;
        }
    }
    return false;
}

} // namespace kurobridge::purebe::core::business
