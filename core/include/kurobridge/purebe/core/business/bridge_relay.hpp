#pragma once

#include "kurobridge/purebe/core/business/admin_table.hpp"
#include "kurobridge/purebe/core/business/config_binding_store.hpp"
#include "kurobridge/purebe/core/business/forward_rules.hpp"
#include "kurobridge/purebe/core/business/message_formatter.hpp"
#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/business/whitelist_service.hpp"
#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/server/business_hooks.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"
#include "kurobridge/purebe/core/server/ws_server.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::business {

// 核心业务中继层：实现 server::BusinessHooks，串联 WsServer 与 PlatformAdapter。
// 所有可热更策略对象（ForwardRules / AdminTable / MessageFormatter / WhitelistService）
// 均支持运行期线程安全原子替换。
class BridgeRelay final : public server::BusinessHooks {
  public:
    BridgeRelay(PlatformAdapter& adapter, ConfigBindingStore& bindings,
                std::shared_ptr<ForwardRules> rules, std::shared_ptr<AdminTable> admins,
                std::shared_ptr<MessageFormatter> formatter, server::KbLogger& logger);

    // 绑定/解绑 WS 服务端出口。
    void attach_server(server::WsServer* ws_server);

    // 热重载策略替换接口（线程安全）。
    void replace_rules(std::shared_ptr<ForwardRules> next_rules);
    void replace_admins(std::shared_ptr<AdminTable> next_admins);
    void replace_formatter(std::shared_ptr<MessageFormatter> next_formatter);
    void set_whitelist_service(std::shared_ptr<WhitelistService> service);
    void set_server_id(std::string server_id);
    void set_live_query_enabled(bool enabled);

    // ---- server::BusinessHooks 实现（WS 入站 -> 游戏） ----

    void on_platform_chat(const protocol::PlatformChatBody& body) override;

    [[nodiscard]] std::optional<protocol::CommandResultBody>
    on_command(const protocol::CommandBody& body) override;

    [[nodiscard]] std::optional<protocol::StatusSnapshot> latest_status() const override;

    [[nodiscard]] std::vector<std::string> channel_bindings() const override;

    // ---- 游戏侧入站事件（游戏 -> WS 广播） ----

    std::size_t on_player_chat(std::string_view player_name, std::string_view content,
                               std::optional<std::string> player_uuid = std::nullopt);

    std::size_t on_player_join(std::string_view player_name,
                               std::optional<std::string> player_uuid = std::nullopt);

    std::size_t on_player_leave(std::string_view player_name,
                                std::optional<std::string> player_uuid = std::nullopt);

    std::size_t on_player_death(std::string_view player_name, std::string_view message,
                                std::optional<std::string> player_uuid = std::nullopt);

    std::size_t on_player_kick(std::string_view player_name, std::string_view reason,
                               std::optional<std::string> operator_name = std::nullopt,
                               std::optional<std::string> player_uuid = std::nullopt);

    std::size_t on_player_ban(std::string_view player_name, std::string_view reason,
                              std::optional<std::string> operator_name = std::nullopt,
                              std::optional<std::string> player_uuid = std::nullopt);

    std::size_t push_status(const protocol::StatusSnapshot& snapshot);
    std::size_t broadcast_server_start();
    std::size_t broadcast_server_stop();
    std::size_t broadcast_bindings_updated();

  private:
    [[nodiscard]] protocol::EventEnvelopeMeta make_meta(const std::string& server_id) const;
    [[nodiscard]] static std::uint64_t now_epoch_ms();
    [[nodiscard]] static std::vector<std::string> split_output_lines(std::string_view output);

    PlatformAdapter& adapter_;
    ConfigBindingStore& bindings_;
    server::KbLogger& logger_;

    mutable std::mutex state_mutex_;
    std::shared_ptr<ForwardRules> rules_;
    std::shared_ptr<AdminTable> admins_;
    std::shared_ptr<MessageFormatter> formatter_;
    std::shared_ptr<WhitelistService> whitelist_service_;
    server::WsServer* ws_server_ = nullptr;
    std::string server_id_;
    bool live_query_enabled_ = true;
    mutable std::optional<protocol::StatusSnapshot> cached_status_;
};

} // namespace kurobridge::purebe::core::business
