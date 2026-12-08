#pragma once

#include "kurobridge/purebe/core/business/bridge_relay.hpp"
#include "kurobridge/purebe/core/business/config.hpp"
#include "kurobridge/purebe/core/business/config_binding_store.hpp"
#include "kurobridge/purebe/core/business/config_reload_report.hpp"
#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/business/whitelist_service.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"
#include "kurobridge/purebe/core/server/ws_server.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::business {

enum class RuntimeState {
    Stopped,
    Running,
};

// 通用插件生命周期协调器：整合配置引导、配置加载、业务中继与原生 WS 服务端。
// 默认使用 NativeWsServer，也支持注入自定义 WsServer 以便单测。
class BridgeRuntime {
  public:
    BridgeRuntime(PlatformAdapter& adapter, server::KbLogger& logger,
                  std::unique_ptr<server::WsServer> ws_server = nullptr);

    ~BridgeRuntime();

    BridgeRuntime(const BridgeRuntime&) = delete;
    BridgeRuntime& operator=(const BridgeRuntime&) = delete;

    // 使用内存配置直接启动运行时。
    [[nodiscard]] bool start(const PureConfig& config);

    // 从指定配置文件或数据目录启动：缺失时自动引导生成默认 config.jsonc，校验非空 token 后启动。
    [[nodiscard]] bool start_from_file(const std::filesystem::path& config_path);

    // 优雅停止运行时：广播 server_stop、关闭 WS 服务端并释放业务组件。
    void stop();

    // 热重载内存配置：自动热更 channels/admins/commands/forward/format/whitelist/status/debug；
    // 若冷字段（如 ws.host/ws.port/ws.path/token）变化则视 allow_ws_restart 决定是否重启监听。
    [[nodiscard]] bool reload(const PureConfig& config, bool allow_ws_restart = true);

    // 从文件热重载配置（不重启 WS 监听，失败保留旧配置并抛 ConfigException），返回差异报告。
    [[nodiscard]] ConfigReloadReport reload_from_file(const std::filesystem::path& config_path);

    // ---- 游戏侧事件转发快捷入口 ----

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

    // ---- 运行状态查询 ----

    [[nodiscard]] RuntimeState state() const noexcept {
        return state_;
    }
    [[nodiscard]] const PureConfig& config() const noexcept {
        return config_;
    }
    [[nodiscard]] std::uint16_t bound_port() const noexcept;
    [[nodiscard]] std::size_t established_count() const noexcept;
    [[nodiscard]] BridgeRelay* relay() noexcept {
        return relay_.get();
    }
    [[nodiscard]] const BridgeRelay* relay() const noexcept {
        return relay_.get();
    }
    [[nodiscard]] const ConfigReloadReport& last_reload_report() const noexcept {
        return last_reload_report_;
    }

  private:
    [[nodiscard]] ConfigReloadReport apply_hot_reload(const PureConfig& next_config);
    [[nodiscard]] server::WsServerConfig build_ws_config(const PureConfig& config) const;

    PlatformAdapter& adapter_;
    server::KbLogger& logger_;
    bool using_custom_ws_server_ = false;
    std::unique_ptr<server::WsServer> ws_server_;
    std::unique_ptr<ConfigBindingStore> bindings_;
    std::shared_ptr<WhitelistService> whitelist_service_;
    std::unique_ptr<BridgeRelay> relay_;
    std::optional<std::filesystem::path> state_file_path_;
    PureConfig config_{};
    ConfigReloadReport last_reload_report_{};
    RuntimeState state_ = RuntimeState::Stopped;
};

} // namespace kurobridge::purebe::core::business
