#include "kurobridge/purebe/core/business/config_reload_report.hpp"

#include <unordered_set>

namespace kurobridge::purebe::core::business {

namespace {

bool same_channel_set(const std::vector<std::string>& lhs, const std::vector<std::string>& rhs) {
    const std::unordered_set<std::string> left_set(lhs.begin(), lhs.end());
    const std::unordered_set<std::string> right_set(rhs.begin(), rhs.end());
    return left_set == right_set;
}

} // namespace

ConfigReloadReport ConfigReloadReport::diff(const PureConfig& previous, const PureConfig& next) {
    ConfigReloadReport report{};

    if (!same_channel_set(previous.channels, next.channels)) {
        report.bindings_changed = true;
        report.hot_applied.emplace_back("绑定频道（bindings_updated 已广播）");
    } else if (previous.channels != next.channels) {
        report.hot_applied.emplace_back("绑定频道顺序");
    }

    if (previous.admins != next.admins) {
        report.hot_applied.emplace_back("管理员表");
    }
    if (previous.commands != next.commands) {
        report.hot_applied.emplace_back("命令权限配置");
    }
    if (previous.forward != next.forward) {
        report.hot_applied.emplace_back("转发规则");
    }
    if (previous.format != next.format) {
        report.hot_applied.emplace_back("消息展示格式");
    }
    if (previous.whitelist != next.whitelist) {
        report.hot_applied.emplace_back("白名单配置");
    }
    if (previous.status != next.status) {
        report.hot_applied.emplace_back("状态上报配置");
    }
    if (previous.debug != next.debug) {
        report.hot_applied.emplace_back("调试开关");
    }

    if (previous.token != next.token) {
        report.restart_pending.emplace_back("token");
        report.ws_restart_required = true;
    }
    if (previous.server_id != next.server_id) {
        report.restart_pending.emplace_back("server.id");
        report.ws_restart_required = true;
    }
    if (previous.ws.host != next.ws.host) {
        report.restart_pending.emplace_back("ws.host");
        report.ws_restart_required = true;
    }
    if (previous.ws.port != next.ws.port) {
        report.restart_pending.emplace_back("ws.port");
        report.ws_restart_required = true;
    }
    if (previous.ws.path != next.ws.path) {
        report.restart_pending.emplace_back("ws.path");
        report.ws_restart_required = true;
    }
    if (previous.ws.tls_enabled != next.ws.tls_enabled) {
        report.restart_pending.emplace_back("ws.tls");
        report.ws_restart_required = true;
    }
    if (previous.ws.max_frame_size != next.ws.max_frame_size) {
        report.restart_pending.emplace_back("ws.maxFrameSize");
        report.ws_restart_required = true;
    }
    if (previous.ws.session.hello_timeout_ms != next.ws.session.hello_timeout_ms) {
        report.restart_pending.emplace_back("ws.helloTimeoutMs");
        report.ws_restart_required = true;
    }
    if (previous.ws.session.idle_timeout_ms != next.ws.session.idle_timeout_ms) {
        report.restart_pending.emplace_back("ws.idleTimeoutMs");
        report.ws_restart_required = true;
    }
    if (previous.ws.session.command_chunk_threshold != next.ws.session.command_chunk_threshold) {
        report.restart_pending.emplace_back("ws.commandChunkThreshold");
        report.ws_restart_required = true;
    }

    return report;
}

} // namespace kurobridge::purebe::core::business
