#pragma once

#include "kurobridge/purebe/core/business/config.hpp"

#include <regex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kurobridge::purebe::core::business {

// 分级命令权限判定表（不可变对象，热重载时整体重建替换）：
// 1. 规范化命令（去首尾空白与前导 '/'），空串拒绝；
// 2. 命中全局黑名单 commands.denied -> 一律拒绝（最高优先级）；
// 3. 命中 admins 频道映射：命中其 denied_commands -> 拒绝；否则 allowed_commands 为空或命中 ->
// 放行；
// 4. 命中 commands.groups 权限组：任一命中组 denied -> 拒绝；否则任一命中组 allowed 为空或命中 ->
// 放行；
// 5. 普通群友（频道已绑定）：命中 commands.public_allowed -> 放行；
// 6. 其余一律拒绝。
class AdminTable {
  public:
    explicit AdminTable(const std::vector<AdminMapping>& admins = {},
                        const CommandPolicyConfig& policy = {});

    [[nodiscard]] bool is_admin(std::string_view channel, std::string_view user_id) const;
    [[nodiscard]] bool is_privileged(std::string_view channel, std::string_view user_id) const;

    [[nodiscard]] bool can_execute(std::string_view channel, std::string_view user_id,
                                   std::string_view command, bool channel_bound = true) const;

    // 规范化命令文本：去除首尾空白并剥离所有前导 '/'。
    [[nodiscard]] static std::string normalize_command(std::string_view command);

  private:
    struct CompiledRule {
        enum class Kind {
            Prefix,
            Wildcard,
            Regex,
        };

        Kind kind = Kind::Prefix;
        std::string prefix_lower;
        std::regex pattern;

        [[nodiscard]] bool matches(std::string_view normalized_command) const;
        [[nodiscard]] static CompiledRule compile(std::string_view raw_rule);
    };

    struct CompiledAdminEntry {
        std::unordered_set<std::string> users;
        std::vector<CompiledRule> allowed;
        std::vector<CompiledRule> denied;
    };

    struct CompiledGroup {
        std::unordered_set<std::string> channels;
        std::unordered_set<std::string> users;
        std::vector<CompiledRule> allowed;
        std::vector<CompiledRule> denied;

        [[nodiscard]] bool matches_user(std::string_view channel, std::string_view user_id) const;
    };

    [[nodiscard]] static std::vector<CompiledRule>
    compile_rules(const std::vector<std::string>& raw_rules);
    [[nodiscard]] static bool matches_any(const std::vector<CompiledRule>& rules,
                                          std::string_view normalized_command);

    std::unordered_map<std::string, CompiledAdminEntry> admins_by_channel_;
    std::vector<CompiledGroup> groups_;
    std::vector<CompiledRule> public_allowed_;
    std::vector<CompiledRule> global_denied_;
};

} // namespace kurobridge::purebe::core::business
