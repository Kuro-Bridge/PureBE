#include "endstone_adapter.hpp"
#include "kurobridge/purebe/core/business/bridge_runtime.hpp"
#include "kurobridge/purebe/core/business/config.hpp"

#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#ifdef PUREBE_ENDSTONE_WITH_SDK
#include <endstone/command/command.h>
#include <endstone/command/command_sender.h>
#include <endstone/event/player/player_chat_event.h>
#include <endstone/event/player/player_death_event.h>
#include <endstone/event/player/player_join_event.h>
#include <endstone/event/player/player_kick_event.h>
#include <endstone/event/player/player_quit_event.h>
#include <endstone/plugin/plugin.h>
#endif

namespace kurobridge::purebe::endstone {

namespace {

std::string join_fields(const std::vector<std::string>& items) {
    if (items.empty()) {
        return "无";
    }
    std::ostringstream oss;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            oss << ", ";
        }
        oss << items[i];
    }
    return oss.str();
}

} // namespace

#ifdef PUREBE_ENDSTONE_WITH_SDK

namespace {

std::optional<std::string> extract_player_id(const ::endstone::Player& player) {
    const std::string xuid = player.getXuid();
    if (!xuid.empty()) {
        return xuid;
    }
    const std::string uuid = player.getUniqueId().str();
    if (!uuid.empty()) {
        return uuid;
    }
    return std::nullopt;
}

} // namespace

// Endstone v0.11 原生 C++ 插件入口，仅做生命周期、事件采集与命令桥接。
class KuroBridgeEndstonePlugin final : public ::endstone::Plugin {
  public:
    void onLoad() override {
        logger_.set_logger(&getLogger());
        logger_.info("KuroBridge PureBE (Endstone) 正在加载");
    }

    void onEnable() override {
        logger_.set_logger(&getLogger());
        adapter_.attach_plugin(this);

        std::error_code ec;
        const std::filesystem::path data_dir = getDataFolder();
        std::filesystem::create_directories(data_dir, ec);
        config_path_ = data_dir / "config.jsonc";

        runtime_ = std::make_unique<core::business::BridgeRuntime>(adapter_, logger_);
        try {
            if (!runtime_->start_from_file(config_path_)) {
                logger_.error("BridgeRuntime 启动失败，请检查配置与监听端口");
                return;
            }
        } catch (const core::business::ConfigException& ex) {
            logger_.error(std::string("配置加载失败: ") + ex.what());
            return;
        } catch (const std::exception& ex) {
            logger_.error(std::string("运行时启动异常: ") + ex.what());
            return;
        }

        registerEvent(&KuroBridgeEndstonePlugin::onPlayerChat, *this);
        registerEvent(&KuroBridgeEndstonePlugin::onPlayerJoin, *this);
        registerEvent(&KuroBridgeEndstonePlugin::onPlayerQuit, *this);
        registerEvent(&KuroBridgeEndstonePlugin::onPlayerDeath, *this);
        registerEvent(&KuroBridgeEndstonePlugin::onPlayerKick, *this);
    }

    void onDisable() override {
        if (runtime_) {
            runtime_->stop();
            runtime_.reset();
        }
        adapter_.detach_plugin();
        logger_.info("KuroBridge PureBE (Endstone) 已停用");
    }

    bool onCommand(::endstone::CommandSender& sender, const ::endstone::Command& command,
                   const std::vector<std::string>& args) override {
        if (command.getName() != "kurobridge") {
            return false;
        }

        if (args.empty()) {
            sender.sendMessage("[PureBE] 用法: /kurobridge <status|reload>");
            return true;
        }

        const std::string& sub = args[0];
        if (sub == "status") {
            if (!runtime_ || runtime_->state() != core::business::RuntimeState::Running) {
                sender.sendMessage("[PureBE] 状态: 未运行");
                return true;
            }
            const auto& cfg = runtime_->config();
            const auto players = adapter_.online_players();
            std::ostringstream oss;
            oss << "[PureBE] 状态: 运行中 | 监听: ws://" << cfg.ws.host << ":"
                << runtime_->bound_port() << cfg.ws.path
                << " | 已连接对端: " << runtime_->established_count()
                << " | 在线玩家: " << players.size();
            sender.sendMessage(oss.str());
            return true;
        }

        if (sub == "reload") {
            if (!runtime_) {
                sender.sendMessage("[PureBE] 运行时尚未初始化");
                return true;
            }
            try {
                const auto report = runtime_->reload_from_file(config_path_);
                if (!report.has_changes()) {
                    sender.sendMessage("[PureBE] 配置重载完成，未检测到变更");
                    return true;
                }
                std::ostringstream oss;
                oss << "[PureBE] 配置重载完成 | 热生效: " << join_fields(report.hot_applied);
                if (!report.restart_pending.empty()) {
                    oss << " | 需重启生效: " << join_fields(report.restart_pending);
                }
                sender.sendMessage(oss.str());
            } catch (const std::exception& ex) {
                sender.sendErrorMessage(std::string("[PureBE] 重载失败: ") + ex.what());
            }
            return true;
        }

        sender.sendErrorMessage("[PureBE] 未知子命令，用法: /kurobridge <status|reload>");
        return true;
    }

  private:
    void onPlayerChat(::endstone::PlayerChatEvent& event) {
        if (!runtime_ || event.isCancelled()) {
            return;
        }
        const auto& player = event.getPlayer();
        (void)runtime_->on_player_chat(player.getName(), event.getMessage(),
                                       extract_player_id(player));
    }

    void onPlayerJoin(::endstone::PlayerJoinEvent& event) {
        if (!runtime_) {
            return;
        }
        const auto& player = event.getPlayer();
        (void)runtime_->on_player_join(player.getName(), extract_player_id(player));
    }

    void onPlayerQuit(::endstone::PlayerQuitEvent& event) {
        if (!runtime_) {
            return;
        }
        const auto& player = event.getPlayer();
        (void)runtime_->on_player_leave(player.getName(), extract_player_id(player));
    }

    void onPlayerDeath(::endstone::PlayerDeathEvent& event) {
        if (!runtime_) {
            return;
        }
        const auto& player = event.getPlayer();
        const std::string death_msg = event.getDeathMessage().value_or(player.getName() + " died");
        (void)runtime_->on_player_death(player.getName(), death_msg, extract_player_id(player));
    }

    void onPlayerKick(::endstone::PlayerKickEvent& event) {
        if (!runtime_ || event.isCancelled()) {
            return;
        }
        const auto& player = event.getPlayer();
        (void)runtime_->on_player_kick(player.getName(), event.getReason(), std::nullopt,
                                       extract_player_id(player));
    }

    EndstoneLogger logger_;
    EndstoneAdapter adapter_;
    std::filesystem::path config_path_;
    std::unique_ptr<core::business::BridgeRuntime> runtime_;
};

} // namespace kurobridge::purebe::endstone

ENDSTONE_PLUGIN("kurobridge_purebe", "0.1.0",
                kurobridge::purebe::endstone::KuroBridgeEndstonePlugin) {
    description = "KuroBridge PureBE 原生基岩版 WebSocket 桥接插件";
    authors = {"KuroBridge"};

    command("kurobridge")
        .description("查看 KuroBridge PureBE 状态或热重载配置")
        .usages("/kurobridge <status|reload>")
        .permissions("kurobridge.admin");

    permission("kurobridge.admin")
        .description("允许执行 /kurobridge 管理命令")
        .default_(::endstone::PermissionDefault::Operator);
}

#else

// 无 Endstone SDK 时的插件宿主骨架：确保接口层与生命周期协调逻辑可独立零告警编译。
class EndstonePluginHost final {
  public:
    bool enable(const std::filesystem::path& config_path) {
        config_path_ = config_path;
        runtime_ = std::make_unique<core::business::BridgeRuntime>(adapter_, logger_);
        try {
            return runtime_->start_from_file(config_path_);
        } catch (const std::exception& ex) {
            logger_.error(std::string("启动失败: ") + ex.what());
            return false;
        }
    }

    void disable() {
        if (runtime_) {
            runtime_->stop();
            runtime_.reset();
        }
    }

    [[nodiscard]] std::string reload_summary() {
        if (!runtime_) {
            return "运行时尚未启动";
        }
        const auto report = runtime_->reload_from_file(config_path_);
        if (!report.has_changes()) {
            return "配置无变更";
        }
        return "热生效=" + join_fields(report.hot_applied) +
               " 需重启=" + join_fields(report.restart_pending);
    }

  private:
    EndstoneLogger logger_;
    EndstoneAdapter adapter_;
    std::filesystem::path config_path_;
    std::unique_ptr<core::business::BridgeRuntime> runtime_;
};

} // namespace kurobridge::purebe::endstone

#endif
