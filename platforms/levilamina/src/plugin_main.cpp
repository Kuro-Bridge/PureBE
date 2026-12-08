#include "kurobridge/purebe/core/business/bridge_runtime.hpp"
#include "kurobridge/purebe/core/business/config.hpp"
#include "levilamina_adapter.hpp"

#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef PUREBE_LEVILAMINA_WITH_SDK
#include <ll/api/event/EventBus.h>
#include <ll/api/event/ListenerBase.h>
#include <ll/api/event/player/PlayerChatEvent.h>
#include <ll/api/event/player/PlayerDieEvent.h>
#include <ll/api/event/player/PlayerDisconnectEvent.h>
#include <ll/api/event/player/PlayerJoinEvent.h>
#include <ll/api/mod/NativeMod.h>
#include <ll/api/mod/RegisterHelper.h>
#endif

namespace kurobridge::purebe::levilamina {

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

// LeviLamina 原生 C++ Mod 生命周期协调器（load / enable / disable）。
// 仅负责生命周期、事件桥接与命令分发，零 LSE / QuickJS / Node.js 依赖。
class KuroBridgeLeviLaminaMod final {
  public:
#ifdef PUREBE_LEVILAMINA_WITH_SDK
    explicit KuroBridgeLeviLaminaMod(ll::mod::NativeMod& self) : self_(self) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const noexcept {
        return self_;
    }
#else
    explicit KuroBridgeLeviLaminaMod(
        std::filesystem::path data_dir = std::filesystem::path("plugins") / "KuroBridgePureBE")
        : data_dir_(std::move(data_dir)) {}
#endif

    bool load() {
#ifdef PUREBE_LEVILAMINA_WITH_SDK
        logger_.set_logger(&self_.getLogger());
        config_path_ = self_.getConfigDir() / "config.jsonc";
#else
        config_path_ = data_dir_ / "config.jsonc";
#endif
        logger_.info("KuroBridge PureBE (LeviLamina) 已加载");
        return true;
    }

    bool enable() {
#ifdef PUREBE_LEVILAMINA_WITH_SDK
        logger_.set_logger(&self_.getLogger());
        adapter_.attach_mod(&self_);
#endif
        std::error_code ec;
        if (!config_path_.parent_path().empty()) {
            std::filesystem::create_directories(config_path_.parent_path(), ec);
        }

        runtime_ = std::make_unique<core::business::BridgeRuntime>(adapter_, logger_);
        try {
            if (!runtime_->start_from_file(config_path_)) {
                logger_.error("BridgeRuntime 启动失败，请检查配置与监听端口");
                return false;
            }
        } catch (const core::business::ConfigException& ex) {
            logger_.error(std::string("配置加载失败: ") + ex.what());
            return false;
        } catch (const std::exception& ex) {
            logger_.error(std::string("运行时启动异常: ") + ex.what());
            return false;
        }

        register_event_listeners();
        return true;
    }

    bool disable() {
        unregister_event_listeners();
        if (runtime_) {
            runtime_->stop();
            runtime_.reset();
        }
#ifdef PUREBE_LEVILAMINA_WITH_SDK
        adapter_.detach_mod();
#endif
        logger_.info("KuroBridge PureBE (LeviLamina) 已停用");
        return true;
    }

    // 处理 /kurobridge <status|reload> 管理命令，返回面向执行者的文本回执。
    [[nodiscard]] std::string handle_admin_command(std::string_view subcommand) {
        if (subcommand == "status") {
            if (!runtime_ || runtime_->state() != core::business::RuntimeState::Running) {
                return "[PureBE] 状态: 未运行";
            }
            const auto& cfg = runtime_->config();
            const auto players = adapter_.online_players();
            std::ostringstream oss;
            oss << "[PureBE] 状态: 运行中 | 监听: ws://" << cfg.ws.host << ":"
                << runtime_->bound_port() << cfg.ws.path
                << " | 已连接对端: " << runtime_->established_count()
                << " | 在线玩家: " << players.size();
            return oss.str();
        }

        if (subcommand == "reload") {
            if (!runtime_) {
                return "[PureBE] 运行时尚未初始化";
            }
            try {
                const auto report = runtime_->reload_from_file(config_path_);
                if (!report.has_changes()) {
                    return "[PureBE] 配置重载完成，未检测到变更";
                }
                std::ostringstream oss;
                oss << "[PureBE] 配置重载完成 | 热生效: " << join_fields(report.hot_applied);
                if (!report.restart_pending.empty()) {
                    oss << " | 需重启生效: " << join_fields(report.restart_pending);
                }
                return oss.str();
            } catch (const std::exception& ex) {
                return std::string("[PureBE] 重载失败: ") + ex.what();
            }
        }

        return "[PureBE] 用法: /kurobridge <status|reload>";
    }

  private:
    void register_event_listeners() {
#ifdef PUREBE_LEVILAMINA_WITH_SDK
        auto& bus = ll::event::EventBus::getInstance();

        listeners_.push_back(bus.emplaceListener<ll::event::PlayerChatEvent>(
            [this](ll::event::PlayerChatEvent& event) {
                if (!runtime_) {
                    return;
                }
                auto& player = event.self();
                const std::string xuid = player.getXuid();
                (void)runtime_->on_player_chat(player.getRealName(), event.message(),
                                               xuid.empty() ? std::nullopt
                                                            : std::optional<std::string>(xuid));
            }));

        listeners_.push_back(bus.emplaceListener<ll::event::PlayerJoinEvent>(
            [this](ll::event::PlayerJoinEvent& event) {
                if (!runtime_) {
                    return;
                }
                auto& player = event.self();
                const std::string xuid = player.getXuid();
                (void)runtime_->on_player_join(player.getRealName(),
                                               xuid.empty() ? std::nullopt
                                                            : std::optional<std::string>(xuid));
            }));

        listeners_.push_back(bus.emplaceListener<ll::event::PlayerDisconnectEvent>(
            [this](ll::event::PlayerDisconnectEvent& event) {
                if (!runtime_) {
                    return;
                }
                auto& player = event.self();
                const std::string xuid = player.getXuid();
                (void)runtime_->on_player_leave(player.getRealName(),
                                                xuid.empty() ? std::nullopt
                                                             : std::optional<std::string>(xuid));
            }));

        listeners_.push_back(bus.emplaceListener<ll::event::PlayerDieEvent>(
            [this](ll::event::PlayerDieEvent& event) {
                if (!runtime_) {
                    return;
                }
                auto& player = event.self();
                const std::string xuid = player.getXuid();
                (void)runtime_->on_player_death(
                    player.getRealName(), player.getRealName() + " died",
                    xuid.empty() ? std::nullopt : std::optional<std::string>(xuid));
            }));
#endif
    }

    void unregister_event_listeners() {
#ifdef PUREBE_LEVILAMINA_WITH_SDK
        auto& bus = ll::event::EventBus::getInstance();
        for (auto& listener : listeners_) {
            if (listener) {
                bus.removeListener(listener);
            }
        }
        listeners_.clear();
#endif
    }

#ifdef PUREBE_LEVILAMINA_WITH_SDK
    ll::mod::NativeMod& self_;
    std::vector<ll::event::ListenerPtr> listeners_;
#else
    std::filesystem::path data_dir_;
#endif
    LeviLaminaLogger logger_;
    LeviLaminaAdapter adapter_;
    std::filesystem::path config_path_;
    std::unique_ptr<core::business::BridgeRuntime> runtime_;
};

#ifdef PUREBE_LEVILAMINA_WITH_SDK
namespace {

std::unique_ptr<KuroBridgeLeviLaminaMod>& mod_instance() {
    static std::unique_ptr<KuroBridgeLeviLaminaMod> instance;
    return instance;
}

} // namespace

class ModEntry final {
  public:
    static ModEntry& getInstance() {
        static ModEntry instance;
        return instance;
    }

    [[nodiscard]] ll::mod::NativeMod& getSelf() const {
        return *self_;
    }

    bool load(ll::mod::NativeMod& self) {
        self_ = &self;
        mod_instance() = std::make_unique<KuroBridgeLeviLaminaMod>(self);
        return mod_instance()->load();
    }

    bool enable() {
        return mod_instance() ? mod_instance()->enable() : false;
    }

    bool disable() {
        const bool ok = mod_instance() ? mod_instance()->disable() : true;
        mod_instance().reset();
        return ok;
    }

  private:
    ll::mod::NativeMod* self_ = nullptr;
};

LL_REGISTER_MOD(ModEntry, ModEntry::getInstance());
#endif

} // namespace kurobridge::purebe::levilamina
