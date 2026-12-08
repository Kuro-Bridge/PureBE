#pragma once

#include "kurobridge/purebe/core/business/admin_table.hpp"
#include "kurobridge/purebe/core/business/config.hpp"
#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/protocol/messages.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::business {

// 白名单自助绑定、待审批队列与管理员结构化操作服务。
// 所有真实白名单增删查操作均通过 PlatformAdapter 落盘。
class WhitelistService {
  public:
    WhitelistService(PlatformAdapter& adapter, WhitelistConfig config, server::KbLogger& logger,
                     std::optional<std::filesystem::path> state_file = std::nullopt);

    // 热重载白名单配置。
    void update_config(const WhitelistConfig& next_config);

    // 尝试按结构化白名单命令路由处理：
    // - 命中白名单路由时返回 CommandResultBody；
    // - 未命中时返回 std::nullopt 交由常规命令通道执行。
    [[nodiscard]] std::optional<protocol::CommandResultBody>
    try_handle(const protocol::CommandBody& body, const AdminTable& admins, bool channel_bound);

  private:
    struct PendingRequest {
        std::string channel;
        std::string user_id;
        std::string player;
    };

    [[nodiscard]] protocol::CommandResultBody
    handle_self_service(std::string_view sub, std::optional<std::string_view> arg,
                        bool has_extra_args, std::string_view channel, std::string_view user_id,
                        const AdminTable& admins, bool channel_bound);

    [[nodiscard]] protocol::CommandResultBody handle_me(std::string_view channel,
                                                        std::string_view user_id) const;

    [[nodiscard]] protocol::CommandResultBody
    handle_bind(std::string_view channel, std::string_view user_id, std::string_view player);

    [[nodiscard]] protocol::CommandResultBody
    handle_unbind(std::string_view channel, std::string_view user_id,
                  std::optional<std::string_view> requested_player);

    [[nodiscard]] protocol::CommandResultBody
    handle_approval(std::string_view sub, std::optional<std::string_view> arg, bool has_extra_args);

    [[nodiscard]] protocol::CommandResultBody
    handle_standard(std::string_view sub, std::optional<std::string_view> arg, bool has_extra_args);

    [[nodiscard]] bool is_valid_username(std::string_view player) const;
    void record_binding_locked(const std::string& user_key, const std::string& player);
    void remove_player_record_locked(std::string_view player);
    void load_state_if_present();
    void save_state_safely_locked();

    [[nodiscard]] static std::string to_lower_ascii(std::string_view text);
    [[nodiscard]] static std::string make_user_key(std::string_view channel,
                                                   std::string_view user_id);
    [[nodiscard]] static protocol::CommandResultBody make_ok(std::vector<std::string> lines);
    [[nodiscard]] static protocol::CommandResultBody
    make_err(std::string message, std::optional<std::string> code = std::nullopt);

    PlatformAdapter& adapter_;
    server::KbLogger& logger_;
    std::optional<std::filesystem::path> state_file_;

    mutable std::mutex mutex_;
    WhitelistConfig config_;
    std::regex username_pattern_;
    std::map<std::string, std::vector<std::string>> bindings_by_user_;
    std::map<std::string, std::string> owner_by_player_lower_;
    std::map<std::string, PendingRequest> pending_by_player_lower_;
};

} // namespace kurobridge::purebe::core::business
