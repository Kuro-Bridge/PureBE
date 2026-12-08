#include "kurobridge/purebe/core/business/bridge_runtime.hpp"
#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/protocol/messages.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "test_util.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

using namespace kurobridge::purebe::core;
using namespace kurobridge::purebe::core::protocol;

class MemoryLogger final : public server::KbLogger {
  public:
    void log(server::LogLevel level, std::string_view message) override {
        std::lock_guard<std::mutex> lock(mutex_);
        entries.emplace_back(level, std::string(message));
    }

    std::size_t count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries.size();
    }

    mutable std::mutex mutex_;
    std::vector<std::pair<server::LogLevel, std::string>> entries;
};

class FakeAdapter final : public business::PlatformAdapter {
  public:
    [[nodiscard]] std::string_view platform_name() const noexcept override {
        return "fake-be";
    }

    [[nodiscard]] std::string server_version() const override {
        return "1.21.50-bds";
    }

    void run_on_main_thread(std::function<void()> task) override {
        if (task) {
            std::move(task)();
        }
    }

    void broadcast_message(std::string_view message) override {
        std::lock_guard<std::mutex> lock(mutex_);
        broadcasts.emplace_back(message);
    }

    [[nodiscard]] business::CommandResult execute_command(std::string_view command) override {
        std::lock_guard<std::mutex> lock(mutex_);
        executed_commands.emplace_back(command);
        return business::CommandResult{true, "executed: " + std::string(command)};
    }

    [[nodiscard]] std::vector<business::PlayerInfo> online_players() const override {
        return {
            business::PlayerInfo{.name = "Steve", .xuid = "2535412345678901"},
            business::PlayerInfo{.name = "Alex", .xuid = "2535412345678902"},
        };
    }

    [[nodiscard]] business::ServerStatusInfo server_status() const override {
        business::ServerStatusInfo info{};
        info.players = online_players();
        info.online_players = static_cast<std::uint64_t>(info.players.size());
        info.max_players = 20;
        info.tps = 19.8;
        info.mspt = 12.5;
        info.uptime_seconds = 3600;
        return info;
    }

    std::vector<std::string> snapshot_broadcasts() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return broadcasts;
    }

    std::vector<std::string> snapshot_commands() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return executed_commands;
    }

  private:
    mutable std::mutex mutex_;
    std::vector<std::string> broadcasts;
    std::vector<std::string> executed_commands;
};

#ifdef _WIN32
using TestSocket = SOCKET;
constexpr TestSocket kBadSocket = INVALID_SOCKET;
void close_test_socket(TestSocket fd) noexcept {
    if (fd != kBadSocket) {
        ::closesocket(fd);
    }
}
#else
using TestSocket = int;
constexpr TestSocket kBadSocket = -1;
void close_test_socket(TestSocket fd) noexcept {
    if (fd != kBadSocket) {
        ::close(fd);
    }
}
#endif

struct ClientWsFrame {
    std::uint8_t opcode = 0;
    std::string payload;
};

class LoopbackWsClient {
  public:
    LoopbackWsClient() = default;
    ~LoopbackWsClient() {
        close();
    }

    bool connect_and_upgrade(std::uint16_t port, std::string_view path = "/kurobridge",
                             std::string_view subprotocol = ProtocolVersions::kWsSubprotocol) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (fd_ == kBadSocket) {
            return false;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        if (::connect(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
            close();
            return false;
        }

        const std::string req = "GET " + std::string(path) +
                                " HTTP/1.1\r\n"
                                "Host: 127.0.0.1:" +
                                std::to_string(port) +
                                "\r\n"
                                "Upgrade: websocket\r\n"
                                "Connection: Upgrade\r\n"
                                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                                "Sec-WebSocket-Version: 13\r\n"
                                "Sec-WebSocket-Protocol: " +
                                std::string(subprotocol) + "\r\n\r\n";

        if (!send_all(req)) {
            close();
            return false;
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (recv_buf_.find("\r\n\r\n") == std::string::npos) {
            if (!recv_some(deadline)) {
                close();
                return false;
            }
        }

        const std::size_t end_pos = recv_buf_.find("\r\n\r\n");
        const std::string headers = recv_buf_.substr(0, end_pos + 4U);
        recv_buf_.erase(0, end_pos + 4U);
        return headers.find("HTTP/1.1 101 ") == 0;
    }

    bool send_text(std::string_view payload) {
        std::string raw;
        raw.reserve(payload.size() + 14U);
        raw.push_back(static_cast<char>(0x81U));

        const std::size_t len = payload.size();
        if (len <= 125U) {
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(0x80U | len)));
        } else {
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(0x80U | 126U)));
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>((len >> 8U) & 0xFFU)));
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(len & 0xFFU)));
        }

        constexpr std::array<std::uint8_t, 4> kMask = {0x12U, 0x34U, 0x56U, 0x78U};
        for (const auto m : kMask) {
            raw.push_back(static_cast<char>(m));
        }
        for (std::size_t i = 0; i < len; ++i) {
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(payload[i]) ^ kMask[i & 3U]));
        }
        return send_all(raw);
    }

    std::optional<ClientWsFrame> recv_frame(int timeout_ms = 2000) {
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        for (;;) {
            if (auto parsed = try_parse()) {
                return parsed;
            }
            if (!recv_some(deadline)) {
                return std::nullopt;
            }
        }
    }

    void close() noexcept {
        close_test_socket(fd_);
        fd_ = kBadSocket;
    }

  private:
    bool send_all(std::string_view data) {
        std::size_t offset = 0;
        while (offset < data.size()) {
#ifdef _WIN32
            const auto n =
                ::send(fd_, data.data() + offset, static_cast<int>(data.size() - offset), 0);
#else
            const auto n = ::send(fd_, data.data() + offset, data.size() - offset, 0);
#endif
            if (n <= 0) {
                return false;
            }
            offset += static_cast<std::size_t>(n);
        }
        return true;
    }

    bool recv_some(std::chrono::steady_clock::time_point deadline) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        const auto rem_ms = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        const int wait_ms = rem_ms > 0 ? rem_ms : 1;

#ifdef _WIN32
        WSAPOLLFD pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        if (::WSAPoll(&pfd, 1, wait_ms) <= 0) {
            return false;
        }
#else
        struct pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        if (::poll(&pfd, 1, wait_ms) <= 0) {
            return false;
        }
#endif

        char buf[4096];
#ifdef _WIN32
        const auto n = ::recv(fd_, buf, static_cast<int>(sizeof(buf)), 0);
#else
        const auto n = ::recv(fd_, buf, sizeof(buf), 0);
#endif
        if (n <= 0) {
            return false;
        }
        recv_buf_.append(buf, static_cast<std::size_t>(n));
        return true;
    }

    std::optional<ClientWsFrame> try_parse() {
        if (recv_buf_.size() < 2U) {
            return std::nullopt;
        }
        const auto b0 = static_cast<std::uint8_t>(recv_buf_[0]);
        const auto b1 = static_cast<std::uint8_t>(recv_buf_[1]);
        std::size_t offset = 2U;
        std::uint64_t len = b1 & 0x7FU;
        if (len == 126U) {
            if (recv_buf_.size() < offset + 2U) {
                return std::nullopt;
            }
            len = (static_cast<std::uint64_t>(static_cast<std::uint8_t>(recv_buf_[offset])) << 8U) |
                  static_cast<std::uint64_t>(static_cast<std::uint8_t>(recv_buf_[offset + 1U]));
            offset += 2U;
        } else if (len == 127U) {
            if (recv_buf_.size() < offset + 8U) {
                return std::nullopt;
            }
            len = 0;
            for (std::size_t i = 0; i < 8U; ++i) {
                len = (len << 8U) |
                      static_cast<std::uint64_t>(static_cast<std::uint8_t>(recv_buf_[offset + i]));
            }
            offset += 8U;
        }
        if (recv_buf_.size() - offset < static_cast<std::size_t>(len)) {
            return std::nullopt;
        }
        ClientWsFrame frame{};
        frame.opcode = b0 & 0x0FU;
        frame.payload = recv_buf_.substr(offset, static_cast<std::size_t>(len));
        recv_buf_.erase(0, offset + static_cast<std::size_t>(len));
        return frame;
    }

    TestSocket fd_ = kBadSocket;
    std::string recv_buf_;
};

void write_text_file(const std::filesystem::path& path, std::string_view content) {
    std::ofstream ofs(path, std::ios::out | std::ios::binary | std::ios::trunc);
    PUREBE_ASSERT(ofs.is_open());
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.flush();
    PUREBE_ASSERT(ofs.good());
}

bool wait_for_broadcast_count(const FakeAdapter& adapter, std::size_t expected,
                              int timeout_ms = 2000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (adapter.snapshot_broadcasts().size() >= expected) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return adapter.snapshot_broadcasts().size() >= expected;
}

void test_noop_runtime_lifecycle() {
    MemoryLogger logger;
    FakeAdapter adapter;
    business::BridgeRuntime runtime(adapter, logger, std::make_unique<server::NoopWsServer>());

    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Stopped);

    business::PureConfig cfg{};
    cfg.server_id = "be-test";
    cfg.ws.port = 25582;

    PUREBE_ASSERT(runtime.start(cfg));
    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Running);
    PUREBE_ASSERT(runtime.config().ws.port == 25582);

    // 重复启动应返回 false 并记录告警日志。
    PUREBE_ASSERT(!runtime.start(cfg));

    // 重载端口配置平滑重启。
    cfg.ws.port = 25583;
    PUREBE_ASSERT(runtime.reload(cfg));
    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Running);
    PUREBE_ASSERT(runtime.config().ws.port == 25583);

    runtime.stop();
    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Stopped);
    PUREBE_ASSERT(logger.count() > 0U);
}

void test_end_to_end_loopback_and_hot_reload() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temp_dir =
        std::filesystem::temp_directory_path() / ("purebe_e2e_" + std::to_string(stamp));
    std::filesystem::create_directories(temp_dir);
    const auto config_path = temp_dir / "config.jsonc";

    const std::string initial_config = R"jsonc(
// 端到端集成测试配置
{
    "channels": ["10001"],
    "token": "e2e-secret-token",
    "server": { "id": "purebe-e2e" },
    "ws": {
        "host": "127.0.0.1",
        "port": 0, // 动态分配空闲端口
        "path": "/kurobridge"
    },
    "admins": [
        { "channel": "10001", "users": ["admin_1"] }
    ],
    "commands": {
        "denied": ["stop"],
        "publicAllowed": ["list"]
    },
    "forward": {
        "gameToPlatform": true,
        "platformToGame": true,
        "suppressLeaveOnKick": true,
        "filter": {
            "keywords": ["敏感词"]
        }
    },
    "display": {
        "prefix": "[QQ] ",
        "platformChatFormat": "{prefix}<{sender}> {content}",
        "translateColorCodes": false
    }
}
)jsonc";
    write_text_file(config_path, initial_config);

    MemoryLogger logger;
    FakeAdapter adapter;
    business::BridgeRuntime runtime(adapter, logger);

    PUREBE_ASSERT(runtime.start_from_file(config_path));
    const std::uint16_t port = runtime.bound_port();
    PUREBE_ASSERT(port > 0U);

    // 1. 真实 WS 客户端连接并完成握手。
    LoopbackWsClient client;
    PUREBE_ASSERT(client.connect_and_upgrade(port));

    const HelloBody hello{
        .peer_id = "koishi-e2e",
        .platform = "koishi",
        .version = "4.0.0",
        .protocol_version = std::string(ProtocolVersions::kProtocolVersion),
        .token = "e2e-secret-token",
        .client = "e2e-test/1.0",
        .capabilities = std::vector<std::string>{"command_streaming"},
    };
    const std::string hello_id = "11111111-1111-4111-8111-111111111111";
    PUREBE_ASSERT(client.send_text(
        FrameCodec::encode(FrameCodec::make_request("hello", hello_id, to_json(hello)))));

    const auto ack_raw = client.recv_frame();
    PUREBE_ASSERT(ack_raw.has_value() && ack_raw->opcode == 0x1U);
    const Frame ack_frame = FrameCodec::parse_wire(ack_raw->payload);
    OutboundFrames::validate(ack_frame);
    const auto ack_body = OutboundFrames::parse_hello_ack(ack_frame);
    PUREBE_ASSERT(std::holds_alternative<HelloAckOkBody>(ack_body));
    const auto& ack_ok = std::get<HelloAckOkBody>(ack_body);
    PUREBE_ASSERT(ack_ok.server_id == "purebe-e2e");
    PUREBE_ASSERT(ack_ok.version == "1.21.50-bds");
    PUREBE_ASSERT(ack_ok.channel_bindings.size() == 1U && ack_ok.channel_bindings[0] == "10001");
    PUREBE_ASSERT(runtime.established_count() == 1U);

    // 2. 双向聊天：平台 -> 游戏（正常消息放行，敏感词被拦截）。
    const Frame blocked_chat = FrameCodec::make_event("chat", to_json(PlatformChatBody{
                                                                  .channel = "10001",
                                                                  .sender = "Alice",
                                                                  .content = "包含敏感词的消息",
                                                              }));
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(blocked_chat)));

    const Frame ok_chat = FrameCodec::make_event("chat", to_json(PlatformChatBody{
                                                             .channel = "10001",
                                                             .sender = "Alice",
                                                             .content = "你好世界",
                                                         }));
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(ok_chat)));
    PUREBE_ASSERT(wait_for_broadcast_count(adapter, 1U));
    const auto broadcasts_after_chat = adapter.snapshot_broadcasts();
    PUREBE_ASSERT(broadcasts_after_chat.size() == 1U);
    PUREBE_ASSERT(broadcasts_after_chat[0] == "[QQ] <Alice> 你好世界");

    // 双向聊天：游戏 -> 平台。
    PUREBE_ASSERT(runtime.on_player_chat("Steve", "hi from bedrock") == 1U);
    const auto game_chat_raw = client.recv_frame();
    PUREBE_ASSERT(game_chat_raw.has_value() && game_chat_raw->opcode == 0x1U);
    const Frame game_chat_frame = FrameCodec::parse_wire(game_chat_raw->payload);
    OutboundFrames::validate(game_chat_frame);
    PUREBE_ASSERT(game_chat_frame.type == "chat");
    const auto parsed_game_chat = OutboundFrames::parse_game_chat(game_chat_frame);
    PUREBE_ASSERT(parsed_game_chat.channel == "10001");
    PUREBE_ASSERT(parsed_game_chat.player.player_name == "Steve");
    PUREBE_ASSERT(parsed_game_chat.content == "hi from bedrock");

    // 踢出后紧跟退服去重：仅发出 kick，抑制紧随的 leave。
    PUREBE_ASSERT(runtime.on_player_kick("Alex", "spam", "Console") == 1U);
    PUREBE_ASSERT(runtime.on_player_leave("Alex") == 0U);
    const auto kick_raw = client.recv_frame();
    PUREBE_ASSERT(kick_raw.has_value() && kick_raw->opcode == 0x1U);
    const Frame kick_frame = FrameCodec::parse_wire(kick_raw->payload);
    OutboundFrames::validate(kick_frame);
    PUREBE_ASSERT(kick_frame.type == "kick");

    // 3. 命令鉴权：未授权拒绝、全局黑名单拒绝、管理员放行。
    const std::string cmd_deny_id = "22222222-2222-4222-8222-222222222222";
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(FrameCodec::make_request(
        "command", cmd_deny_id,
        to_json(CommandBody{.command = "say hack", .source = {"10001", "guest_1"}})))));
    const auto deny_raw = client.recv_frame();
    PUREBE_ASSERT(deny_raw.has_value());
    const auto deny_res =
        OutboundFrames::parse_command_result(FrameCodec::parse_wire(deny_raw->payload));
    PUREBE_ASSERT(std::holds_alternative<ErrorBody>(deny_res));
    PUREBE_ASSERT(std::get<ErrorBody>(deny_res).code == ErrorCodes::kForbidden);

    const std::string cmd_blacklist_id = "33333333-3333-4333-8333-333333333333";
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(FrameCodec::make_request(
        "command", cmd_blacklist_id,
        to_json(CommandBody{.command = "stop", .source = {"10001", "admin_1"}})))));
    const auto bl_raw = client.recv_frame();
    PUREBE_ASSERT(bl_raw.has_value());
    const auto bl_res =
        OutboundFrames::parse_command_result(FrameCodec::parse_wire(bl_raw->payload));
    PUREBE_ASSERT(std::holds_alternative<ErrorBody>(bl_res));
    PUREBE_ASSERT(std::get<ErrorBody>(bl_res).code == ErrorCodes::kForbidden);

    const std::string cmd_ok_id = "44444444-4444-4444-8444-444444444444";
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(FrameCodec::make_request(
        "command", cmd_ok_id,
        to_json(CommandBody{.command = "say hello", .source = {"10001", "admin_1"}})))));
    const auto ok_raw = client.recv_frame();
    PUREBE_ASSERT(ok_raw.has_value());
    const auto ok_res =
        OutboundFrames::parse_command_result(FrameCodec::parse_wire(ok_raw->payload));
    PUREBE_ASSERT(std::holds_alternative<CommandResultOkBody>(ok_res));
    const auto& ok_lines = std::get<CommandResultOkBody>(ok_res).output;
    PUREBE_ASSERT(ok_lines.has_value() && ok_lines->size() == 1U &&
                  (*ok_lines)[0] == "executed: say hello");
    PUREBE_ASSERT(adapter.snapshot_commands().size() == 1U);

    // 4. query 查询：status / players / bindings。
    const std::string q_status_id = "55555555-5555-4555-8555-555555555555";
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(
        FrameCodec::make_request("query", q_status_id, to_json(QueryBody{QueryKind::Status})))));
    const auto q_status_raw = client.recv_frame();
    PUREBE_ASSERT(q_status_raw.has_value());
    const Frame q_status_frame = FrameCodec::parse_wire(q_status_raw->payload);
    OutboundFrames::validate(q_status_frame);
    const auto q_status_res = OutboundFrames::parse_query_result(q_status_frame);
    PUREBE_ASSERT(std::holds_alternative<QueryStatusOkBody>(q_status_res));
    PUREBE_ASSERT(std::get<QueryStatusOkBody>(q_status_res).data.online_players == 2U);

    const std::string q_players_id = "66666666-6666-4666-8666-666666666666";
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(
        FrameCodec::make_request("query", q_players_id, to_json(QueryBody{QueryKind::Players})))));
    const auto q_players_raw = client.recv_frame();
    PUREBE_ASSERT(q_players_raw.has_value());
    const auto q_players_res =
        OutboundFrames::parse_query_result(FrameCodec::parse_wire(q_players_raw->payload));
    PUREBE_ASSERT(std::holds_alternative<QueryPlayersOkBody>(q_players_res));
    PUREBE_ASSERT(std::get<QueryPlayersOkBody>(q_players_res).data.size() == 2U);

    // 5. 配置热重载：新增绑定频道 20002 并更改展示前缀，验证客户端立即收到 bindings_updated 帧！
    const std::string reloaded_config = R"jsonc(
{
    "channels": ["10001", "20002"],
    "token": "e2e-secret-token",
    "server": { "id": "purebe-e2e" },
    "ws": {
        "host": "127.0.0.1",
        "port": 0,
        "path": "/kurobridge"
    },
    "admins": [
        { "channel": "10001", "users": ["admin_1"] }
    ],
    "display": {
        "prefix": "[NEW] ",
        "platformChatFormat": "{prefix}<{sender}> {content}",
        "translateColorCodes": false
    }
}
)jsonc";
    write_text_file(config_path, reloaded_config);

    const business::ConfigReloadReport report = runtime.reload_from_file(config_path);
    PUREBE_ASSERT(report.bindings_changed);
    PUREBE_ASSERT(!report.ws_restart_required);

    const auto updated_raw = client.recv_frame();
    PUREBE_ASSERT(updated_raw.has_value() && updated_raw->opcode == 0x1U);
    const Frame updated_frame = FrameCodec::parse_wire(updated_raw->payload);
    OutboundFrames::validate(updated_frame);
    PUREBE_ASSERT(updated_frame.type == "bindings_updated");
    const auto updated_body = OutboundFrames::parse_bindings_updated(updated_frame);
    PUREBE_ASSERT(updated_body.channel_bindings.size() == 2U);
    PUREBE_ASSERT(updated_body.channel_bindings[0] == "10001");
    PUREBE_ASSERT(updated_body.channel_bindings[1] == "20002");

    // 验证新频道 20002 与新前缀 [NEW] 已立即生效。
    const Frame new_ch_chat = FrameCodec::make_event("chat", to_json(PlatformChatBody{
                                                                 .channel = "20002",
                                                                 .sender = "Bob",
                                                                 .content = "after reload",
                                                             }));
    PUREBE_ASSERT(client.send_text(FrameCodec::encode(new_ch_chat)));
    PUREBE_ASSERT(wait_for_broadcast_count(adapter, 2U));
    const auto broadcasts_after_reload = adapter.snapshot_broadcasts();
    PUREBE_ASSERT(broadcasts_after_reload.back() == "[NEW] <Bob> after reload");

    runtime.stop();
    client.close();
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
}

} // namespace

int main() {
    test_noop_runtime_lifecycle();
    test_end_to_end_loopback_and_hot_reload();
    std::cout << "[PASS] test_bridge_runtime\n";
    return 0;
}
