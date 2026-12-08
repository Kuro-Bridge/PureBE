#pragma once

#include "kurobridge/purebe/core/business/config.hpp"

#include <string>
#include <vector>

namespace kurobridge::purebe::core::business {

// 新旧配置对比报告（热重载回执的唯一事实来源）。
struct ConfigReloadReport {
    std::vector<std::string> hot_applied;
    std::vector<std::string> restart_pending;
    bool bindings_changed = false;
    bool ws_restart_required = false;

    // 机械对比新旧配置，划分热更生效项与需重启生效项。
    [[nodiscard]] static ConfigReloadReport diff(const PureConfig& previous,
                                                 const PureConfig& next);

    [[nodiscard]] bool has_changes() const noexcept {
        return !hot_applied.empty() || !restart_pending.empty();
    }

    bool operator==(const ConfigReloadReport&) const = default;
};

} // namespace kurobridge::purebe::core::business
