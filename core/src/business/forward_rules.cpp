#include "kurobridge/purebe/core/business/forward_rules.hpp"

#include <cctype>
#include <string>

namespace kurobridge::purebe::core::business {

ForwardRules::ForwardRules(ForwardConfig config) : config_(std::move(config)) {
    compiled_regexes_.reserve(config_.regexes.size());
    for (const auto& expr : config_.regexes) {
        compiled_regexes_.emplace_back(expr, std::regex::ECMAScript);
    }
}

bool ForwardRules::should_forward(const ForwardContext& context) const {
    if (context.direction == ForwardDirection::GameToPlatform && !config_.game_to_platform) {
        return false;
    }
    if (context.direction == ForwardDirection::PlatformToGame && !config_.platform_to_game) {
        return false;
    }
    if (!context.event_type.empty() && !config_.is_event_enabled(context.event_type)) {
        return false;
    }

    if (!context.content.empty()) {
        for (const auto& keyword : config_.keywords) {
            if (!keyword.empty() && context.content.find(keyword) != std::string_view::npos) {
                return false;
            }
        }
        if (!compiled_regexes_.empty()) {
            const std::string content_str(context.content);
            for (const auto& pattern : compiled_regexes_) {
                if (std::regex_search(content_str, pattern)) {
                    return false;
                }
            }
        }
    }

    return true;
}

void ForwardRules::record_kick(std::string_view player_name, Clock::time_point now) {
    if (!config_.suppress_leave_on_kick || config_.kick_leave_dedup_window_ms == 0U ||
        player_name.empty()) {
        return;
    }

    const std::string key = to_lower_ascii(player_name);
    std::lock_guard<std::mutex> lock(dedup_mutex_);
    recent_kicks_[key] = now;
}

bool ForwardRules::should_suppress_leave(std::string_view player_name, Clock::time_point now) {
    if (!config_.suppress_leave_on_kick || config_.kick_leave_dedup_window_ms == 0U ||
        player_name.empty()) {
        return false;
    }

    const std::string key = to_lower_ascii(player_name);
    const auto window = std::chrono::milliseconds(config_.kick_leave_dedup_window_ms);

    std::lock_guard<std::mutex> lock(dedup_mutex_);
    // 清理过期条目，防止长时间运行后 map 膨胀。
    for (auto it = recent_kicks_.begin(); it != recent_kicks_.end();) {
        if (now >= it->second && (now - it->second) > window) {
            it = recent_kicks_.erase(it);
        } else {
            ++it;
        }
    }

    const auto it = recent_kicks_.find(key);
    if (it == recent_kicks_.end()) {
        return false;
    }

    const bool within_window = now >= it->second && (now - it->second) <= window;
    recent_kicks_.erase(it);
    return within_window;
}

std::string ForwardRules::to_lower_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

} // namespace kurobridge::purebe::core::business
