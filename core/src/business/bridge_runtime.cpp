#include "kurobridge/purebe/core/business/bridge_runtime.hpp"

#include "kurobridge/purebe/core/business/admin_table.hpp"
#include "kurobridge/purebe/core/business/config_bootstrap.hpp"
#include "kurobridge/purebe/core/business/config_loader.hpp"
#include "kurobridge/purebe/core/business/forward_rules.hpp"
#include "kurobridge/purebe/core/business/message_formatter.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"

#include <memory>
#include <string>
#include <utility>

namespace kurobridge::purebe::core::business {

BridgeRuntime::BridgeRuntime(PlatformAdapter& adapter, server::KbLogger& logger,
                             std::unique_ptr<server::WsServer> ws_server)
    : adapter_(adapter), logger_(logger), using_custom_ws_server_(ws_server != nullptr),
      ws_server_(std::move(ws_server)) {}

BridgeRuntime::~BridgeRuntime() {
    stop();
}

server::WsServerConfig BridgeRuntime::build_ws_config(const PureConfig& config) const {
    server::WsServerConfig ws_cfg = config.ws;
    ws_cfg.session.server_id = config.server_id;
    ws_cfg.session.server_version = adapter_.server_version();
    ws_cfg.session.token = config.token;
    return ws_cfg;
}

bool BridgeRuntime::start(const PureConfig& config) {
    if (state_ == RuntimeState::Running) {
        logger_.warn("BridgeRuntime 已处于运行状态，忽略重复启动");
        return false;
    }

    auto bindings = std::make_unique<ConfigBindingStore>(config.channels);
    auto rules = std::make_shared<ForwardRules>(config.forward);
    auto admins = std::make_shared<AdminTable>(config.admins, config.commands);
    auto formatter = std::make_shared<MessageFormatter>(config.format);
    auto wl_service =
        std::make_shared<WhitelistService>(adapter_, config.whitelist, logger_, state_file_path_);

    auto relay = std::make_unique<BridgeRelay>(adapter_, *bindings, std::move(rules),
                                               std::move(admins), std::move(formatter), logger_);
    relay->set_server_id(config.server_id);
    relay->set_live_query_enabled(config.status.live_query);
    relay->set_whitelist_service(wl_service);

    if (!using_custom_ws_server_) {
        ws_server_ = std::make_unique<server::NativeWsServer>(logger_, *relay);
    }

    const server::WsServerConfig ws_cfg = build_ws_config(config);
    if (!ws_server_->start(ws_cfg)) {
        logger_.error("WS 服务端启动失败");
        if (!using_custom_ws_server_) {
            ws_server_.reset();
        }
        return false;
    }

    bindings_ = std::move(bindings);
    whitelist_service_ = std::move(wl_service);
    relay_ = std::move(relay);
    relay_->attach_server(ws_server_.get());

    BridgeRelay* relay_raw = relay_.get();
    bindings_->add_change_listener([relay_raw](const std::vector<std::string>&) {
        if (relay_raw != nullptr) {
            (void)relay_raw->broadcast_bindings_updated();
        }
    });

    config_ = config;
    state_ = RuntimeState::Running;
    (void)relay_->broadcast_server_start();

    const std::string info = "PureBE 运行时已启动，平台=" + std::string(adapter_.platform_name()) +
                             "，协议=" + std::string(protocol::ProtocolVersions::kProtocolName) +
                             "@" + std::string(protocol::ProtocolVersions::kProtocolVersion) +
                             "，监听=" + ws_cfg.host + ":" +
                             std::to_string(ws_server_->bound_port()) + ws_cfg.path;
    logger_.info(info);
    return true;
}

bool BridgeRuntime::start_from_file(const std::filesystem::path& config_path) {
    std::filesystem::path target_file = config_path;
    std::error_code ec;
    if (std::filesystem::is_directory(config_path, ec)) {
        target_file = ConfigBootstrap::resolve_config_file(config_path);
    }

    if (ConfigBootstrap::ensure_config_file(target_file)) {
        logger_.info("已生成带注释的默认配置文件：" + target_file.string());
    }

    const PureConfig loaded = ConfigLoader::load_file(target_file);
    ConfigBootstrap::require_token(loaded, target_file);

    const auto parent = target_file.parent_path();
    if (!parent.empty()) {
        state_file_path_ = parent / "whitelist-bindings.json";
    } else {
        state_file_path_ = std::filesystem::path("whitelist-bindings.json");
    }

    return start(loaded);
}

void BridgeRuntime::stop() {
    if (state_ == RuntimeState::Stopped) {
        return;
    }

    if (relay_) {
        (void)relay_->broadcast_server_stop();
        relay_->attach_server(nullptr);
    }

    if (ws_server_) {
        ws_server_->stop();
        if (!using_custom_ws_server_) {
            ws_server_.reset();
        }
    }

    relay_.reset();
    whitelist_service_.reset();
    bindings_.reset();
    state_ = RuntimeState::Stopped;
    logger_.info("PureBE 运行时已停止");
}

ConfigReloadReport BridgeRuntime::apply_hot_reload(const PureConfig& next_config) {
    const ConfigReloadReport report = ConfigReloadReport::diff(config_, next_config);

    if (bindings_) {
        (void)bindings_->replace(next_config.channels);
    }
    if (relay_) {
        if (next_config.admins != config_.admins || next_config.commands != config_.commands) {
            relay_->replace_admins(
                std::make_shared<AdminTable>(next_config.admins, next_config.commands));
        }
        if (next_config.forward != config_.forward) {
            relay_->replace_rules(std::make_shared<ForwardRules>(next_config.forward));
        }
        if (next_config.format != config_.format) {
            relay_->replace_formatter(std::make_shared<MessageFormatter>(next_config.format));
        }
        if (next_config.status != config_.status) {
            relay_->set_live_query_enabled(next_config.status.live_query);
        }
    }
    if (whitelist_service_ && next_config.whitelist != config_.whitelist) {
        whitelist_service_->update_config(next_config.whitelist);
    }

    // 保留热更字段到当前配置；冷字段在未重启 WS 时也更新快照以便后续 diff 一致。
    config_ = next_config;
    last_reload_report_ = report;
    return report;
}

bool BridgeRuntime::reload(const PureConfig& config, bool allow_ws_restart) {
    if (state_ != RuntimeState::Running) {
        return start(config);
    }

    const ConfigReloadReport report = ConfigReloadReport::diff(config_, config);
    if (report.ws_restart_required && allow_ws_restart) {
        last_reload_report_ = report;
        stop();
        return start(config);
    }

    (void)apply_hot_reload(config);
    return true;
}

ConfigReloadReport BridgeRuntime::reload_from_file(const std::filesystem::path& config_path) {
    if (state_ != RuntimeState::Running) {
        throw ConfigException("BridgeRuntime 未处于运行状态，无法执行热重载");
    }

    std::filesystem::path target_file = config_path;
    std::error_code ec;
    if (std::filesystem::is_directory(config_path, ec)) {
        target_file = ConfigBootstrap::resolve_config_file(config_path);
    }

    // 解析或校验失败直接抛 ConfigException，完整保留旧配置。
    const PureConfig next_config = ConfigLoader::load_file(target_file);
    if (next_config.token.empty()) {
        logger_.warn("检测到重载配置中 token 为空：本次运行继续使用旧 token，下次重启将拒绝启动");
    }

    const ConfigReloadReport report = apply_hot_reload(next_config);
    logger_.info("已完成配置热重载：" + target_file.string());
    return report;
}

std::size_t BridgeRuntime::on_player_chat(std::string_view player_name, std::string_view content,
                                          std::optional<std::string> player_uuid) {
    return relay_ ? relay_->on_player_chat(player_name, content, std::move(player_uuid)) : 0U;
}

std::size_t BridgeRuntime::on_player_join(std::string_view player_name,
                                          std::optional<std::string> player_uuid) {
    return relay_ ? relay_->on_player_join(player_name, std::move(player_uuid)) : 0U;
}

std::size_t BridgeRuntime::on_player_leave(std::string_view player_name,
                                           std::optional<std::string> player_uuid) {
    return relay_ ? relay_->on_player_leave(player_name, std::move(player_uuid)) : 0U;
}

std::size_t BridgeRuntime::on_player_death(std::string_view player_name, std::string_view message,
                                           std::optional<std::string> player_uuid) {
    return relay_ ? relay_->on_player_death(player_name, message, std::move(player_uuid)) : 0U;
}

std::size_t BridgeRuntime::on_player_kick(std::string_view player_name, std::string_view reason,
                                          std::optional<std::string> operator_name,
                                          std::optional<std::string> player_uuid) {
    return relay_ ? relay_->on_player_kick(player_name, reason, std::move(operator_name),
                                           std::move(player_uuid))
                  : 0U;
}

std::uint16_t BridgeRuntime::bound_port() const noexcept {
    return ws_server_ ? ws_server_->bound_port() : 0U;
}

std::size_t BridgeRuntime::established_count() const noexcept {
    return ws_server_ ? ws_server_->established_count() : 0U;
}

} // namespace kurobridge::purebe::core::business
