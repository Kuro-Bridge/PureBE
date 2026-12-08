#include "kurobridge/purebe/core/business/admin_table.hpp"
#include "kurobridge/purebe/core/business/config.hpp"
#include "kurobridge/purebe/core/business/config_binding_store.hpp"
#include "kurobridge/purebe/core/business/config_bootstrap.hpp"
#include "kurobridge/purebe/core/business/config_loader.hpp"
#include "kurobridge/purebe/core/business/config_reload_report.hpp"
#include "kurobridge/purebe/core/business/forward_rules.hpp"
#include "kurobridge/purebe/core/business/message_formatter.hpp"
#include "kurobridge/purebe/core/business/platform_adapter.hpp"
#include "kurobridge/purebe/core/business/whitelist_service.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

namespace {

using namespace kurobridge::purebe::core;
using namespace kurobridge::purebe::core::business;

class SilentLogger final : public server::KbLogger {
  public:
    void log(server::LogLevel level, std::string_view message) override {
        (void)level;
        (void)message;
    }
};

class MockWhitelistAdapter final : public PlatformAdapter {
  public:
    [[nodiscard]] std::string_view platform_name() const noexcept override {
        return "mock-be";
    }

    void run_on_main_thread(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    void broadcast_message(std::string_view message) override {
        broadcasts.emplace_back(message);
    }

    [[nodiscard]] CommandResult execute_command(std::string_view command) override {
        return CommandResult{true, std::string(command)};
    }

    [[nodiscard]] CommandResult whitelist_add(std::string_view player_name) override {
        const std::string name(player_name);
        if (std::find(whitelisted.begin(), whitelisted.end(), name) == whitelisted.end()) {
            whitelisted.push_back(name);
        }
        return CommandResult{true, "added " + name};
    }

    [[nodiscard]] CommandResult whitelist_remove(std::string_view player_name) override {
        whitelisted.erase(
            std::remove(whitelisted.begin(), whitelisted.end(), std::string(player_name)),
            whitelisted.end());
        return CommandResult{true, "removed " + std::string(player_name)};
    }

    [[nodiscard]] std::vector<std::string> whitelist_list() override {
        return whitelisted;
    }

    std::vector<std::string> broadcasts;
    std::vector<std::string> whitelisted;
};

struct TempDirGuard {
    std::filesystem::path dir;

    explicit TempDirGuard(std::string_view suffix) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() /
              ("purebe_test_" + std::string(suffix) + "_" + std::to_string(stamp));
        std::filesystem::create_directories(dir);
    }

    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

void test_jsonc_strip_and_parse() {
    // 含 BOM、行注释、块注释、字符串内伪注释、转义引号、尾逗号。
    const std::string jsonc =
        "\xEF\xBB\xBF"
        "// 顶部行注释\n"
        "{\n"
        "  /* 块注释\n"
        "     跨多行 */\n"
        "  \"channels\": [\"1001\", \"1002\", \"1001\",],\n"
        "  \"token\": \"http://example.com/*keep*/\\\"//still-string\\\"\",\n"
        "  \"server\": { \"id\": \"be-main\", },\n"
        "  \"ws\": {\n"
        "    \"host\": \"127.0.0.1\",\n"
        "    \"port\": 25580.0, // 数学整数应被接受\n"
        "    \"path\": \"/kurobridge\",\n"
        "    \"maxFrameSize\": 2048,\n"
        "    \"helloTimeoutMs\": 5000,\n"
        "    \"idleTimeoutMs\": 15000,\n"
        "  },\n"
        "  \"forward\": {\n"
        "    \"gameToPlatform\": true,\n"
        "    \"platformToGame\": false,\n"
        "    \"suppressLeaveOnKick\": true,\n"
        "    \"kickLeaveDedupWindowMs\": 3000,\n"
        "    \"events\": { \"death\": false, },\n"
        "    \"filter\": { \"keywords\": [\"bad\"], \"regexes\": [\"^secret_\"], },\n"
        "  },\n"
        "  \"display\": {\n"
        "    \"prefix\": \"&b[群] \",\n"
        "    \"platformChatFormat\": \"{prefix}<{sender}> {content}\",\n"
        "    \"translateColorCodes\": true,\n"
        "  },\n"
        "  \"debug\": true,\n"
        "}\n";

    const PureConfig cfg = ConfigLoader::parse(jsonc);
    PUREBE_ASSERT(cfg.channels.size() == 2U);
    PUREBE_ASSERT(cfg.channels[0] == "1001" && cfg.channels[1] == "1002");
    PUREBE_ASSERT(cfg.token == "http://example.com/*keep*/\"//still-string\"");
    PUREBE_ASSERT(cfg.server_id == "be-main");
    PUREBE_ASSERT(cfg.ws.host == "127.0.0.1");
    PUREBE_ASSERT(cfg.ws.port == 25580);
    PUREBE_ASSERT(cfg.ws.path == "/kurobridge");
    PUREBE_ASSERT(cfg.ws.max_frame_size == 2048U);
    PUREBE_ASSERT(cfg.ws.session.hello_timeout_ms == 5000U);
    PUREBE_ASSERT(cfg.ws.session.idle_timeout_ms == 15000U);
    PUREBE_ASSERT(cfg.forward.game_to_platform == true);
    PUREBE_ASSERT(cfg.forward.platform_to_game == false);
    PUREBE_ASSERT(cfg.forward.kick_leave_dedup_window_ms == 3000U);
    PUREBE_ASSERT(!cfg.forward.is_event_enabled("death"));
    PUREBE_ASSERT(cfg.forward.is_event_enabled("chat"));
    PUREBE_ASSERT(cfg.format.prefix == "&b[群] ");
    PUREBE_ASSERT(cfg.debug == true);
}

void test_invalid_configs_throw() {
    auto expect_throws = [](std::string_view bad_jsonc) {
        bool threw = false;
        try {
            (void)ConfigLoader::parse(bad_jsonc);
        } catch (const ConfigException&) {
            threw = true;
        }
        PUREBE_ASSERT(threw);
    };

    // 未闭合块注释。
    expect_throws("{ /* unclosed \"channels\": [] }");
    // 根节点非对象。
    expect_throws("[]");
    // 缺少必填 channels。
    expect_throws("{ \"token\": \"abc\" }");
    // 非法端口（小数 / 超范围 / 负数）。
    expect_throws("{ \"channels\": [], \"ws\": { \"port\": 25580.5 } }");
    expect_throws("{ \"channels\": [], \"ws\": { \"port\": 70000 } }");
    expect_throws("{ \"channels\": [], \"ws\": { \"port\": -1 } }");
    // ws.path 不以 '/' 开头。
    expect_throws("{ \"channels\": [], \"ws\": { \"path\": \"kurobridge\" } }");
    // maxFrameSize 过小。
    expect_throws("{ \"channels\": [], \"ws\": { \"maxFrameSize\": 100 } }");
    // 非法正则。
    expect_throws(
        "{ \"channels\": [], \"forward\": { \"filter\": { \"regexes\": [\"[unclosed\"] } } }");
    expect_throws("{ \"channels\": [], \"commands\": { \"denied\": [\"regex:[bad\"] } }");
    expect_throws("{ \"channels\": [], \"commands\": { \"denied\": [\"regex:\"] } }");
    expect_throws("{ \"channels\": [], \"whitelist\": { \"usernameRegex\": \"[bad\" } }");
}

void test_config_bootstrap_and_reload_report() {
    TempDirGuard tmp("bootstrap");
    const auto nested_config = tmp.dir / "nested" / "config.jsonc";

    // 首启自动创建父目录并写出默认配置。
    PUREBE_ASSERT(ConfigBootstrap::ensure_config_file(nested_config));
    PUREBE_ASSERT(std::filesystem::exists(nested_config));
    // 已存在时不再覆盖。
    PUREBE_ASSERT(!ConfigBootstrap::ensure_config_file(nested_config));

    const PureConfig loaded = ConfigLoader::load_file(nested_config);
    PUREBE_ASSERT(loaded.token.size() == 32U);
    PUREBE_ASSERT(loaded.ws.host == "127.0.0.1");
    PUREBE_ASSERT(loaded.ws.port == 25580);
    ConfigBootstrap::require_token(loaded, nested_config);

    // 空 token 触发 require_token 异常。
    PureConfig empty_token_cfg = loaded;
    empty_token_cfg.token.clear();
    bool threw = false;
    try {
        ConfigBootstrap::require_token(empty_token_cfg, nested_config);
    } catch (const ConfigException&) {
        threw = true;
    }
    PUREBE_ASSERT(threw);

    // ConfigReloadReport 对比。
    PureConfig hot_next = loaded;
    hot_next.channels = {"114514"};
    hot_next.debug = true;
    const ConfigReloadReport hot_report = ConfigReloadReport::diff(loaded, hot_next);
    PUREBE_ASSERT(hot_report.bindings_changed);
    PUREBE_ASSERT(!hot_report.ws_restart_required);
    PUREBE_ASSERT(!hot_report.hot_applied.empty());
    PUREBE_ASSERT(hot_report.restart_pending.empty());

    PureConfig cold_next = loaded;
    cold_next.ws.port = 25599;
    cold_next.ws.path = "/other";
    const ConfigReloadReport cold_report = ConfigReloadReport::diff(loaded, cold_next);
    PUREBE_ASSERT(!cold_report.bindings_changed);
    PUREBE_ASSERT(cold_report.ws_restart_required);
    PUREBE_ASSERT(cold_report.restart_pending.size() == 2U);
}

void test_binding_store() {
    ConfigBindingStore store({"100", "200"});
    PUREBE_ASSERT(store.is_bound("100"));
    PUREBE_ASSERT(!store.is_bound("300"));

    int notify_count = 0;
    std::vector<std::string> last_notified;
    store.add_change_listener([&](const std::vector<std::string>& next) {
        ++notify_count;
        last_notified = next;
    });

    // 同集合不同顺序：不触发通知。
    PUREBE_ASSERT(!store.replace({"200", "100"}));
    PUREBE_ASSERT(notify_count == 0);
    PUREBE_ASSERT(store.bound_channels()[0] == "200");

    // 集合变化：触发通知。
    PUREBE_ASSERT(store.replace({"200", "300"}));
    PUREBE_ASSERT(notify_count == 1);
    PUREBE_ASSERT(last_notified.size() == 2U && last_notified[1] == "300");
    PUREBE_ASSERT(!store.is_bound("100"));
    PUREBE_ASSERT(store.is_bound("300"));
}

void test_forward_rules() {
    ForwardConfig cfg{};
    cfg.game_to_platform = true;
    cfg.platform_to_game = false;
    cfg.events["death"] = false;
    cfg.keywords = {"违禁词"};
    cfg.regexes = {"^!cmd"};
    cfg.suppress_leave_on_kick = true;
    cfg.kick_leave_dedup_window_ms = 2000;

    ForwardRules rules(cfg);

    PUREBE_ASSERT(rules.should_forward({ForwardDirection::GameToPlatform, "100", "chat", "你好"}));
    PUREBE_ASSERT(!rules.should_forward({ForwardDirection::PlatformToGame, "100", "chat", "你好"}));
    PUREBE_ASSERT(
        !rules.should_forward({ForwardDirection::GameToPlatform, "100", "death", "fell"}));
    PUREBE_ASSERT(
        !rules.should_forward({ForwardDirection::GameToPlatform, "100", "chat", "含违禁词消息"}));
    PUREBE_ASSERT(
        !rules.should_forward({ForwardDirection::GameToPlatform, "100", "chat", "!cmd test"}));

    // 踢出后短窗口内退服去重。
    const auto t0 = ForwardRules::Clock::now();
    rules.record_kick("Steve", t0);
    PUREBE_ASSERT(rules.should_suppress_leave("steve", t0 + std::chrono::milliseconds(500)));
    // 已消费，第二次不再抑制。
    PUREBE_ASSERT(!rules.should_suppress_leave("steve", t0 + std::chrono::milliseconds(600)));

    // 超过去重窗口不再抑制。
    rules.record_kick("Alex", t0);
    PUREBE_ASSERT(!rules.should_suppress_leave("Alex", t0 + std::chrono::milliseconds(3000)));
}

void test_admin_table() {
    std::vector<AdminMapping> admins = {
        AdminMapping{
            .channel = "100",
            .users = {"u_admin"},
            .allowed_commands = {},
            .denied_commands = {"op"},
        },
        AdminMapping{
            .channel = "200",
            .users = {"u_limited"},
            .allowed_commands = {"say", "tp *"},
            .denied_commands = {},
        },
    };

    CommandPolicyConfig policy{};
    policy.denied = {"stop", "regex:^execute\\s+as\\s+@a"};
    policy.public_allowed = {"list"};
    policy.groups = {
        CommandGroup{
            .name = "mod",
            .channels = {},
            .users = {"u_mod"},
            .allowed_commands = {"kick *", "regex:^time\\s+set"},
            .denied_commands = {"kick admin"},
        },
    };

    AdminTable table(admins, policy);

    PUREBE_ASSERT(AdminTable::normalize_command("  //list uuids ") == "list uuids");
    PUREBE_ASSERT(!table.can_execute("100", "u_admin", "   "));

    // 全局黑名单最高优先级。
    PUREBE_ASSERT(!table.can_execute("100", "u_admin", "/stop"));
    PUREBE_ASSERT(!table.can_execute("100", "u_admin", "execute as @a run kill"));

    // 频道管理员规则。
    PUREBE_ASSERT(table.can_execute("100", "u_admin", "gamemode creative Steve"));
    PUREBE_ASSERT(!table.can_execute("100", "u_admin", "op Steve"));
    PUREBE_ASSERT(table.can_execute("200", "u_limited", "say hello"));
    PUREBE_ASSERT(table.can_execute("200", "u_limited", "tp Steve Alex"));
    PUREBE_ASSERT(!table.can_execute("200", "u_limited", "kill Steve"));

    // 权限组规则（通配符 + 正则 + 组内黑名单）。
    PUREBE_ASSERT(table.can_execute("999", "u_mod", "kick Griefer"));
    PUREBE_ASSERT(!table.can_execute("999", "u_mod", "kick admin"));
    PUREBE_ASSERT(table.can_execute("999", "u_mod", "time set day"));

    // 普通群友白名单：词边界前缀匹配且仅绑定频道生效。
    PUREBE_ASSERT(table.can_execute("100", "u_guest", "list", true));
    PUREBE_ASSERT(table.can_execute("100", "u_guest", "list uuids", true));
    PUREBE_ASSERT(!table.can_execute("100", "u_guest", "listen", true));
    PUREBE_ASSERT(!table.can_execute("100", "u_guest", "list", false));
}

void test_message_formatter() {
    FormatConfig cfg{};
    cfg.prefix = "&a[QQ] ";
    cfg.platform_chat_format = "{prefix}&#1A2b3C<{sender}>&r {content}";
    cfg.translate_color_codes = true;

    MessageFormatter fmt(cfg);
    // sender 含 "{content}" 不应被二次展开，且用户输入中的 "&c" 不应被转换。
    const std::string out = fmt.format_platform_chat("100", "{content}&4", "&cHello & World");
    const std::string expected = "\xC2\xA7"
                                 "a[QQ] "
                                 "\xC2\xA7"
                                 "x\xC2\xA7"
                                 "1\xC2\xA7"
                                 "a\xC2\xA7"
                                 "2\xC2\xA7"
                                 "b\xC2\xA7"
                                 "3\xC2\xA7"
                                 "c"
                                 "<{content}&4>\xC2\xA7"
                                 "r &cHello & World";
    PUREBE_ASSERT(out == expected);

    // 通用模板替换。
    const std::string custom = MessageFormatter::format_template(
        "[{server}] {player}: {message}",
        {{"server", "survival"}, {"player", "Steve"}, {"message", "{player}"}});
    PUREBE_ASSERT(custom == "[survival] Steve: {player}");
}

void test_whitelist_service() {
    TempDirGuard tmp("whitelist");
    const auto state_file = tmp.dir / "whitelist-bindings.json";

    MockWhitelistAdapter adapter;
    SilentLogger logger;

    WhitelistConfig wl_cfg{};
    wl_cfg.enabled = true;
    wl_cfg.self_service = true;
    wl_cfg.require_approval = false;
    wl_cfg.max_bindings_per_user = 1;

    AdminTable admins({AdminMapping{
                          .channel = "100",
                          .users = {"admin1"},
                          .allowed_commands = {},
                          .denied_commands = {},
                      }},
                      {});
    WhitelistService service(adapter, wl_cfg, logger, state_file);

    // 1. 普通群友自助绑定与上限校验。
    const auto bind1 = service.try_handle(
        protocol::CommandBody{.command = "whitelist bind Steve", .source = {"100", "user1"}},
        admins, true);
    PUREBE_ASSERT(bind1.has_value() &&
                  std::holds_alternative<protocol::CommandResultOkBody>(*bind1));
    PUREBE_ASSERT(adapter.whitelisted.size() == 1U && adapter.whitelisted[0] == "Steve");

    const auto bind2 = service.try_handle(
        protocol::CommandBody{.command = "whitelist bind Alex", .source = {"100", "user1"}}, admins,
        true);
    PUREBE_ASSERT(bind2.has_value() && std::holds_alternative<protocol::ErrorBody>(*bind2));

    // 2. 查询本人绑定并解绑。
    const auto me = service.try_handle(
        protocol::CommandBody{.command = "whitelist me", .source = {"100", "user1"}}, admins, true);
    PUREBE_ASSERT(me.has_value() && std::holds_alternative<protocol::CommandResultOkBody>(*me));

    const auto unbind = service.try_handle(
        protocol::CommandBody{.command = "whitelist unbind", .source = {"100", "user1"}}, admins,
        true);
    PUREBE_ASSERT(unbind.has_value() &&
                  std::holds_alternative<protocol::CommandResultOkBody>(*unbind));
    PUREBE_ASSERT(adapter.whitelisted.empty());

    // 3. 开启审批流：提交申请 -> 持久化重启恢复 -> 管理员审批通过。
    wl_cfg.require_approval = true;
    service.update_config(wl_cfg);

    const auto apply = service.try_handle(
        protocol::CommandBody{.command = "whitelist bind Notch", .source = {"100", "user2"}},
        admins, true);
    PUREBE_ASSERT(apply.has_value() &&
                  std::holds_alternative<protocol::CommandResultOkBody>(*apply));
    PUREBE_ASSERT(adapter.whitelisted.empty());

    // 从状态文件重建服务，验证待审批队列持久化。
    WhitelistService reloaded_service(adapter, wl_cfg, logger, state_file);
    const auto pending = reloaded_service.try_handle(
        protocol::CommandBody{.command = "whitelist pending", .source = {"100", "admin1"}}, admins,
        true);
    PUREBE_ASSERT(pending.has_value() &&
                  std::holds_alternative<protocol::CommandResultOkBody>(*pending));

    // 非管理员审批应返回 FORBIDDEN。
    const auto forbidden_approve = reloaded_service.try_handle(
        protocol::CommandBody{.command = "whitelist approve Notch", .source = {"100", "user2"}},
        admins, true);
    PUREBE_ASSERT(forbidden_approve.has_value() &&
                  std::holds_alternative<protocol::ErrorBody>(*forbidden_approve));
    PUREBE_ASSERT(std::get<protocol::ErrorBody>(*forbidden_approve).code ==
                  protocol::ErrorCodes::kForbidden);

    // 管理员审批通过并落盘。
    const auto approved = reloaded_service.try_handle(
        protocol::CommandBody{.command = "whitelist approve Notch", .source = {"100", "admin1"}},
        admins, true);
    PUREBE_ASSERT(approved.has_value() &&
                  std::holds_alternative<protocol::CommandResultOkBody>(*approved));
    PUREBE_ASSERT(adapter.whitelisted.size() == 1U && adapter.whitelisted[0] == "Notch");
}

} // namespace

int main() {
    test_jsonc_strip_and_parse();
    test_invalid_configs_throw();
    test_config_bootstrap_and_reload_report();
    test_binding_store();
    test_forward_rules();
    test_admin_table();
    test_message_formatter();
    test_whitelist_service();
    std::cout << "[PASS] test_business\n";
    return 0;
}
