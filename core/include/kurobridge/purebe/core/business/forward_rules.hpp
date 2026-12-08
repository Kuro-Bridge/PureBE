#pragma once

#include "kurobridge/purebe/core/business/config.hpp"

#include <chrono>
#include <mutex>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kurobridge::purebe::core::business {

enum class ForwardDirection {
    GameToPlatform,
    PlatformToGame,
};

struct ForwardContext {
    ForwardDirection direction = ForwardDirection::GameToPlatform;
    std::string_view channel;
    std::string_view event_type;
    std::string_view content;
};

// 转发规则引擎：判定双向总开关、事件类型开关、关键词/正则内容过滤，
// 以及踢出/封禁后短时间窗口内的退服事件去重。
class ForwardRules {
  public:
    using Clock = std::chrono::steady_clock;

    explicit ForwardRules(ForwardConfig config = {});

    [[nodiscard]] bool should_forward(const ForwardContext& context) const;

    [[nodiscard]] bool suppress_leave_on_kick() const noexcept {
        return config_.suppress_leave_on_kick;
    }

    // 记录玩家被踢出或封禁的时间戳，用于后续短窗口内的 leave 去重。
    void record_kick(std::string_view player_name, Clock::time_point now = Clock::now());

    // 判断指定玩家的 leave 事件是否应被抑制（若命中未过期的踢出记录则消费并返回 true）。
    [[nodiscard]] bool should_suppress_leave(std::string_view player_name,
                                             Clock::time_point now = Clock::now());

    [[nodiscard]] const ForwardConfig& config() const noexcept {
        return config_;
    }

  private:
    static std::string to_lower_ascii(std::string_view text);

    ForwardConfig config_;
    std::vector<std::regex> compiled_regexes_;

    mutable std::mutex dedup_mutex_;
    std::unordered_map<std::string, Clock::time_point> recent_kicks_;
};

} // namespace kurobridge::purebe::core::business
