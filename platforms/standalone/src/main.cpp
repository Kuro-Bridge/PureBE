#include "kurobridge/purebe/core/business/bridge_runtime.hpp"
#include "kurobridge/purebe/core/business/config.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "standalone_adapter.hpp"

#include <atomic>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using kurobridge::purebe::core::business::BridgeRuntime;
using kurobridge::purebe::core::business::ConfigException;
using kurobridge::purebe::core::protocol::ProtocolVersions;
using kurobridge::purebe::standalone::StandaloneAdapter;
using kurobridge::purebe::standalone::StandaloneLogger;

std::atomic<bool> g_stop_requested{false};

void handle_signal(int /*sig*/) noexcept {
    g_stop_requested.store(true, std::memory_order_relaxed);
}

void configure_utf8_unbuffered_stdio() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    (void)std::setvbuf(stdout, nullptr, _IONBF, 0);
    (void)std::setvbuf(stderr, nullptr, _IONBF, 0);
}

std::string trim(std::string_view input) {
    std::size_t begin = 0U;
    while (begin < input.size() && std::isspace(static_cast<unsigned char>(input[begin])) != 0) {
        ++begin;
    }
    std::size_t end = input.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1])) != 0) {
        --end;
    }
    return std::string(input.substr(begin, end - begin));
}

std::string to_lower_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::pair<std::string, std::string> split_first_token(std::string_view text) {
    const std::string trimmed = trim(text);
    const std::size_t pos = trimmed.find(' ');
    if (pos == std::string::npos) {
        return {trimmed, {}};
    }
    return {trimmed.substr(0, pos), trim(std::string_view(trimmed).substr(pos + 1))};
}

std::string join_items(const std::vector<std::string>& items) {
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

void print_version() {
    std::cout << "kurobridge_purebe_standalone 0.1.0 (" << ProtocolVersions::kProtocolName << "@"
              << ProtocolVersions::kProtocolVersion << ")\n"
              << std::flush;
}

void print_usage() {
    std::cout << "用法: kurobridge_purebe_standalone [--config <path>] [--version]\n"
              << "  --config <path>  配置文件路径（默认: plugins/KuroBridgePureBE/config.jsonc）\n"
              << "  --version        打印版本号与协议版本后退出\n"
              << "  --help           打印此帮助信息\n"
              << std::flush;
}

void print_status(const BridgeRuntime& runtime, const StandaloneAdapter& adapter) {
    const auto& cfg = runtime.config();
    const auto players = adapter.online_players();
    std::vector<std::string> names;
    names.reserve(players.size());
    for (const auto& p : players) {
        names.push_back(p.name);
    }
    std::cout << "[PureBE] 状态: 运行中 | 监听: ws://" << cfg.ws.host << ":" << runtime.bound_port()
              << cfg.ws.path << " | 已连接对端: " << runtime.established_count() << " | 在线玩家("
              << players.size() << "): " << join_items(names) << '\n'
              << std::flush;
}

} // namespace

int main(int argc, char** argv) {
    configure_utf8_unbuffered_stdio();

    std::filesystem::path config_path =
        std::filesystem::path("plugins") / "KuroBridgePureBE" / "config.jsonc";

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--version" || arg == "-v") {
            print_version();
            return 0;
        }
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        }
        if (arg == "--config") {
            if (i + 1 >= argc) {
                std::cerr << "[PureBE][ERROR] --config 缺少路径参数\n" << std::flush;
                return 2;
            }
            config_path = std::filesystem::path(argv[++i]);
            continue;
        }
        std::cerr << "[PureBE][ERROR] 未知参数: " << arg << '\n' << std::flush;
        print_usage();
        return 2;
    }

    (void)std::signal(SIGINT, handle_signal);
    (void)std::signal(SIGTERM, handle_signal);

    StandaloneLogger logger(false);
    StandaloneAdapter adapter(20, [](std::string_view message) {
        std::cout << "[GameBroadcast] " << message << '\n' << std::flush;
    });
    adapter.start_main_thread_pump();

    BridgeRuntime runtime(adapter, logger);
    try {
        if (!runtime.start_from_file(config_path)) {
            logger.error("独立宿主启动失败");
            adapter.stop_main_thread_pump();
            return 1;
        }
    } catch (const ConfigException& ex) {
        logger.error(std::string("配置校验失败: ") + ex.what());
        adapter.stop_main_thread_pump();
        return 1;
    } catch (const std::exception& ex) {
        logger.error(std::string("运行时启动异常: ") + ex.what());
        adapter.stop_main_thread_pump();
        return 1;
    }

    logger.set_debug_enabled(runtime.config().debug);

    const auto& cfg = runtime.config();
    std::cout << "[PureBE] Done (standalone) ws://" << cfg.ws.host << ":" << runtime.bound_port()
              << cfg.ws.path << '\n'
              << std::flush;

    std::string raw_line;
    while (!g_stop_requested.load(std::memory_order_relaxed) && std::getline(std::cin, raw_line)) {
        const std::string line = trim(raw_line);
        if (line.empty()) {
            continue;
        }

        const auto [cmd_raw, rest] = split_first_token(line);
        const std::string cmd = to_lower_ascii(cmd_raw);

        if (cmd == "stop" || cmd == "quit" || cmd == "exit") {
            break;
        }

        if (cmd == "status") {
            print_status(runtime, adapter);
            continue;
        }

        if (cmd == "reload") {
            try {
                const auto report = runtime.reload_from_file(config_path);
                logger.set_debug_enabled(runtime.config().debug);
                if (!report.has_changes()) {
                    std::cout << "[PureBE] 配置重载完成，未检测到变更\n" << std::flush;
                } else {
                    std::cout << "[PureBE] 配置重载完成 | 热生效: "
                              << join_items(report.hot_applied);
                    if (!report.restart_pending.empty()) {
                        std::cout << " | 需重启生效: " << join_items(report.restart_pending);
                    }
                    std::cout << '\n' << std::flush;
                }
            } catch (const std::exception& ex) {
                std::cerr << "[PureBE][ERROR] 重载失败: " << ex.what() << '\n' << std::flush;
            }
            continue;
        }

        if (cmd == "join") {
            if (rest.empty()) {
                std::cerr << "[PureBE][WARN] 用法: join <name>\n" << std::flush;
                continue;
            }
            const std::string xuid = adapter.player_join(rest);
            const std::size_t delivered = runtime.on_player_join(rest, xuid);
            std::cout << "[PureBE] 玩家进服: " << rest << " (投递=" << delivered << ")\n"
                      << std::flush;
            continue;
        }

        if (cmd == "leave") {
            if (rest.empty()) {
                std::cerr << "[PureBE][WARN] 用法: leave <name>\n" << std::flush;
                continue;
            }
            const auto xuid = adapter.player_leave(rest);
            const std::size_t delivered = runtime.on_player_leave(rest, xuid);
            std::cout << "[PureBE] 玩家退服: " << rest << " (投递=" << delivered << ")\n"
                      << std::flush;
            continue;
        }

        if (cmd == "chat") {
            const auto [player_name, message] = split_first_token(rest);
            if (player_name.empty() || message.empty()) {
                std::cerr << "[PureBE][WARN] 用法: chat <name> <message>\n" << std::flush;
                continue;
            }
            const auto xuid = adapter.find_player_xuid(player_name);
            const std::size_t delivered = runtime.on_player_chat(player_name, message, xuid);
            std::cout << "[PureBE] 玩家聊天: <" << player_name << "> " << message
                      << " (投递=" << delivered << ")\n"
                      << std::flush;
            continue;
        }

        if (cmd == "death") {
            const auto [player_name, reason] = split_first_token(rest);
            if (player_name.empty() || reason.empty()) {
                std::cerr << "[PureBE][WARN] 用法: death <name> <reason>\n" << std::flush;
                continue;
            }
            const auto xuid = adapter.find_player_xuid(player_name);
            const std::size_t delivered = runtime.on_player_death(player_name, reason, xuid);
            std::cout << "[PureBE] 玩家死亡: " << player_name << " - " << reason
                      << " (投递=" << delivered << ")\n"
                      << std::flush;
            continue;
        }

        if (cmd == "kick") {
            const auto [player_name, reason] = split_first_token(rest);
            if (player_name.empty()) {
                std::cerr << "[PureBE][WARN] 用法: kick <name> <reason>\n" << std::flush;
                continue;
            }
            const auto xuid = adapter.player_leave(player_name);
            const std::string resolved_reason = reason.empty() ? "Kicked by operator" : reason;
            const std::size_t delivered =
                runtime.on_player_kick(player_name, resolved_reason, std::nullopt, xuid);
            std::cout << "[PureBE] 玩家被踢: " << player_name << " - " << resolved_reason
                      << " (投递=" << delivered << ")\n"
                      << std::flush;
            continue;
        }

        if (cmd == "list" || cmd == "say" || cmd == "whitelist" || cmd == "allowlist") {
            const auto res = adapter.execute_command(line);
            if (!res.output.empty()) {
                (res.success ? std::cout : std::cerr) << res.output << '\n' << std::flush;
            } else if (res.success && (cmd == "whitelist" || cmd == "allowlist")) {
                std::cout << "(白名单为空)\n" << std::flush;
            }
            continue;
        }

        if (cmd == "help") {
            std::cout << "[PureBE] 可用命令:\n"
                      << "  status                          查看监听地址、对端数与在线玩家\n"
                      << "  reload                          重载配置文件并打印变更摘要\n"
                      << "  join <name>                     模拟玩家进服并广播事件\n"
                      << "  leave <name>                    模拟玩家退服并广播事件\n"
                      << "  chat <name> <message>           模拟玩家聊天并广播事件\n"
                      << "  death <name> <reason>           模拟玩家死亡并广播事件\n"
                      << "  kick <name> <reason>            模拟玩家被踢并广播事件\n"
                      << "  list                            查询在线玩家列表\n"
                      << "  say <message>                   发送服务端广播消息\n"
                      << "  whitelist add|remove|list [n]   管理模拟白名单\n"
                      << "  stop | quit | exit              优雅停服并退出\n"
                      << std::flush;
            continue;
        }

        std::cerr << "[PureBE][WARN] 未知交互命令: " << cmd << "（输入 help 查看可用命令）\n"
                  << std::flush;
    }

    runtime.stop();
    adapter.stop_main_thread_pump();
    return 0;
}
