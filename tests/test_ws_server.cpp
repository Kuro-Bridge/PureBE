#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/protocol/messages.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "kurobridge/purebe/core/server/business_hooks.hpp"
#include "kurobridge/purebe/core/server/command_output_chunker.hpp"
#include "kurobridge/purebe/core/server/logger.hpp"
#include "kurobridge/purebe/core/server/peer_session.hpp"
#include "kurobridge/purebe/core/server/ws_server.hpp"
#include "test_util.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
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

using namespace kurobridge::purebe::core::protocol;
using namespace kurobridge::purebe::core::server;

// ---- 测试用静默日志与业务钩子 ----

class RecordingLogger final : public KbLogger {
  public:
    void log(LogLevel level, std::string_view message) override {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.emplace_back(level, std::string(message));
    }

  private:
    std::mutex mutex_;
    std::vector<std::pair<LogLevel, std::string>> entries_;
};

class TestHooks final : public BusinessHooks {
  public:
    void on_platform_chat(const PlatformChatBody& body) override {
        std::lock_guard<std::mutex> lock(mutex_);
        chats_.push_back(body);
    }

    std::optional<CommandResultBody> on_command(const CommandBody& body) override {
        std::lock_guard<std::mutex> lock(mutex_);
        CommandResultOkBody ok{};
        if (body.command == "long") {
            ok.output = std::vector<std::string>{
                "第一行输出内容：测试中文分段",
                "第二行输出内容：继续测试分段",
                "第三行输出内容：末尾段落结束",
            };
        } else {
            ok.output = std::vector<std::string>{"ok:" + body.command};
        }
        return ok;
    }

    std::optional<StatusSnapshot> latest_status() const override {
        return StatusSnapshot{
            .tps = 20.0,
            .online_players = 2,
            .uptime_seconds = 120,
            .players = std::vector<std::string>{"Steve", "Alex"},
        };
    }

    std::vector<std::string> channel_bindings() const override {
        return {"114514", "1919810"};
    }

    void on_peer_connected(std::string_view peer_id,
                           const std::vector<std::string>& negotiated_capabilities) override {
        (void)negotiated_capabilities;
        std::lock_guard<std::mutex> lock(mutex_);
        connected_peers_.emplace_back(peer_id);
    }

    void on_peer_disconnected(std::string_view peer_id) override {
        std::lock_guard<std::mutex> lock(mutex_);
        disconnected_peers_.emplace_back(peer_id);
    }

    std::size_t chat_count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return chats_.size();
    }

  private:
    mutable std::mutex mutex_;
    std::vector<PlatformChatBody> chats_;
    std::vector<std::string> connected_peers_;
    std::vector<std::string> disconnected_peers_;
};

// ---- 轻量测试用 RFC 6455 客户端 ----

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
    std::uint16_t close_code = 0;
    std::string close_reason;
};

class TestWsClient {
  public:
    TestWsClient() = default;
    ~TestWsClient() {
        close();
    }

    TestWsClient(const TestWsClient&) = delete;
    TestWsClient& operator=(const TestWsClient&) = delete;

    bool connect_and_upgrade(std::uint16_t port, std::string_view path = "/kurobridge",
                             std::string_view subprotocol = ProtocolVersions::kWsSubprotocol,
                             std::string* out_response_headers = nullptr) {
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

        // 使用 RFC 6455 标准测试向量 Key，期望 Accept 为 s3pPLMBiTxaQ9kYGzzhZRbK+xOo=。
        std::string req = "GET " + std::string(path) +
                          " HTTP/1.1\r\n"
                          "Host: 127.0.0.1:" +
                          std::to_string(port) +
                          "\r\n"
                          "Upgrade: websocket\r\n"
                          "Connection: Upgrade\r\n"
                          "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                          "Sec-WebSocket-Version: 13\r\n";
        if (!subprotocol.empty()) {
            req += "Sec-WebSocket-Protocol: " + std::string(subprotocol) + "\r\n";
        }
        req += "\r\n";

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
        if (out_response_headers != nullptr) {
            *out_response_headers = headers;
        }

        return headers.find("HTTP/1.1 101 ") == 0 &&
               headers.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") !=
                   std::string::npos;
    }

    bool send_masked_frame(std::uint8_t opcode, std::string_view payload, bool fin = true) {
        std::string raw;
        raw.reserve(payload.size() + 14U);

        const auto b0 = static_cast<std::uint8_t>((fin ? 0x80U : 0x00U) | (opcode & 0x0FU));
        raw.push_back(static_cast<char>(b0));

        const std::size_t len = payload.size();
        if (len <= 125U) {
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(0x80U | len)));
        } else if (len <= 65535U) {
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(0x80U | 126U)));
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>((len >> 8U) & 0xFFU)));
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(len & 0xFFU)));
        } else {
            raw.push_back(static_cast<char>(static_cast<std::uint8_t>(0x80U | 127U)));
            const auto len64 = static_cast<std::uint64_t>(len);
            for (int shift = 56; shift >= 0; shift -= 8) {
                raw.push_back(
                    static_cast<char>(static_cast<std::uint8_t>((len64 >> shift) & 0xFFU)));
            }
        }

        constexpr std::array<std::uint8_t, 4> kMask = {0x37U, 0xFAU, 0x21U, 0x3DU};
        for (const auto m : kMask) {
            raw.push_back(static_cast<char>(m));
        }
        for (std::size_t i = 0; i < len; ++i) {
            const auto b = static_cast<std::uint8_t>(payload[i]);
            raw.push_back(static_cast<char>(b ^ kMask[i & 3U]));
        }

        return send_all(raw);
    }

    bool send_text(std::string_view text) {
        return send_masked_frame(0x1U, text, true);
    }

    bool send_ping(std::string_view payload) {
        return send_masked_frame(0x9U, payload, true);
    }

    std::optional<ClientWsFrame> recv_frame(int timeout_ms = 2000) {
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

        for (;;) {
            if (auto parsed = try_parse_server_frame()) {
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
        const int ready = ::WSAPoll(&pfd, 1, wait_ms);
#else
        struct pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        const int ready = ::poll(&pfd, 1, wait_ms);
#endif
        if (ready <= 0) {
            return false;
        }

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

    std::optional<ClientWsFrame> try_parse_server_frame() {
        if (recv_buf_.size() < 2U) {
            return std::nullopt;
        }
        const auto b0 = static_cast<std::uint8_t>(recv_buf_[0]);
        const auto b1 = static_cast<std::uint8_t>(recv_buf_[1]);
        const std::uint8_t opcode = b0 & 0x0FU;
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
        frame.opcode = opcode;
        frame.payload = recv_buf_.substr(offset, static_cast<std::size_t>(len));
        recv_buf_.erase(0, offset + static_cast<std::size_t>(len));

        if (opcode == 0x8U && frame.payload.size() >= 2U) {
            frame.close_code = static_cast<std::uint16_t>(
                (static_cast<std::uint16_t>(static_cast<std::uint8_t>(frame.payload[0])) << 8U) |
                static_cast<std::uint16_t>(static_cast<std::uint8_t>(frame.payload[1])));
            frame.close_reason = frame.payload.substr(2U);
        }
        return frame;
    }

    TestSocket fd_ = kBadSocket;
    std::string recv_buf_;
};

std::string make_hello_json(std::string_view id, std::string_view peer_id,
                            std::string_view protocol_version, std::optional<std::string> token,
                            std::optional<std::vector<std::string>> caps = std::nullopt) {
    HelloBody body{
        .peer_id = std::string(peer_id),
        .platform = "koishi-test",
        .version = "1.0.0",
        .protocol_version = std::string(protocol_version),
        .token = std::move(token),
        .client = "purebe-test-client/1.0",
        .capabilities = std::move(caps),
    };
    const auto frame = FrameCodec::make_request("hello", std::string(id), to_json(body));
    return FrameCodec::encode(frame);
}

bool is_valid_utf8(std::string_view s) noexcept {
    std::size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        if ((c & 0x80U) == 0U) {
            ++i;
        } else if ((c & 0xE0U) == 0xC0U) {
            if (i + 1U >= s.size() || (static_cast<unsigned char>(s[i + 1U]) & 0xC0U) != 0x80U) {
                return false;
            }
            i += 2U;
        } else if ((c & 0xF0U) == 0xE0U) {
            if (i + 2U >= s.size() || (static_cast<unsigned char>(s[i + 1U]) & 0xC0U) != 0x80U ||
                (static_cast<unsigned char>(s[i + 2U]) & 0xC0U) != 0x80U) {
                return false;
            }
            i += 3U;
        } else if ((c & 0xF8U) == 0xF0U) {
            if (i + 3U >= s.size() || (static_cast<unsigned char>(s[i + 1U]) & 0xC0U) != 0x80U ||
                (static_cast<unsigned char>(s[i + 2U]) & 0xC0U) != 0x80U ||
                (static_cast<unsigned char>(s[i + 3U]) & 0xC0U) != 0x80U) {
                return false;
            }
            i += 4U;
        } else {
            return false;
        }
    }
    return true;
}

// ---- 测试用例 ----

void test_constant_time_equals() {
    PUREBE_ASSERT(PeerSession::constant_time_equals("secret-token", "secret-token"));
    PUREBE_ASSERT(!PeerSession::constant_time_equals("secret-token", "secret-tokeN"));
    PUREBE_ASSERT(!PeerSession::constant_time_equals("secret-token", "secret"));
    PUREBE_ASSERT(!PeerSession::constant_time_equals("secret", "secret-token"));
    PUREBE_ASSERT(PeerSession::constant_time_equals("", ""));
}

void test_command_output_chunker_utf8() {
    // 1. 短输出与错误体原样返回。
    CommandResultOkBody short_ok_body{};
    short_ok_body.output = std::vector<std::string>{"hi"};
    const CommandResultBody short_ok = short_ok_body;
    const auto short_chunks = CommandOutputChunker::chunk_if_needed(short_ok, 100);
    PUREBE_ASSERT(short_chunks.size() == 1U);
    PUREBE_ASSERT(!std::get<CommandResultOkBody>(short_chunks[0]).chunk_index.has_value());

    const CommandResultBody err = ErrorBody{.error = "boom", .code = "INTERNAL_ERROR"};
    PUREBE_ASSERT(CommandOutputChunker::chunk_if_needed(err, 1).size() == 1U);

    // 2. 多字节 UTF-8（中文 3 字节 + 扩展汉字 4 字节 \xF0\xA0\xAE\xB7）超长单行安全切片。
    const std::string utf8_line =
        "你好世界\xF0\xA0\xAE\xB7测试多字节字符切片\xF0\xA0\xAE\xB7不撕裂编码";
    CommandResultOkBody utf8_ok{};
    utf8_ok.output = std::vector<std::string>{utf8_line};
    const CommandResultBody utf8_body = utf8_ok;
    const auto chunks = CommandOutputChunker::chunk_if_needed(utf8_body, 10U);
    PUREBE_ASSERT(chunks.size() > 1U);

    std::string reassembled;
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        const auto& c = std::get<CommandResultOkBody>(chunks[i]);
        PUREBE_ASSERT(c.output.has_value() && c.output->size() == 1U);
        PUREBE_ASSERT(c.chunk_index == static_cast<std::uint64_t>(i));
        PUREBE_ASSERT(c.total_chunks == static_cast<std::uint64_t>(chunks.size()));
        PUREBE_ASSERT(c.is_final == (i + 1U == chunks.size()));
        PUREBE_ASSERT(is_valid_utf8((*c.output)[0]));
        PUREBE_ASSERT((*c.output)[0].size() <= 10U);
        reassembled += (*c.output)[0];
    }
    PUREBE_ASSERT(reassembled == utf8_line);
}

void test_handshake_ping_command_and_broadcast() {
    RecordingLogger logger;
    TestHooks hooks;
    NativeWsServer server(logger, hooks);

    WsServerConfig config{};
    config.host = "127.0.0.1";
    config.port = 0; // 由操作系统分配随机端口
    config.path = "/kurobridge";
    config.session.server_id = "purebe-test-srv";
    config.session.server_version = "0.2.0";
    config.session.token = "s3cret-token";
    config.session.command_chunk_threshold = 45U; // 触发命令输出多段切分

    PUREBE_ASSERT(server.start(config));
    PUREBE_ASSERT(server.is_running());
    const std::uint16_t port = server.bound_port();
    PUREBE_ASSERT(port > 0);

    // 1. 合法 hello 握手（带 query 参数与子协议协商）。
    TestWsClient client1;
    std::string upgrade_headers;
    PUREBE_ASSERT(client1.connect_and_upgrade(port, "/kurobridge?foo=bar",
                                              ProtocolVersions::kWsSubprotocol, &upgrade_headers));
    PUREBE_ASSERT(upgrade_headers.find("Sec-WebSocket-Protocol: kurobridge-ws.v1") !=
                  std::string::npos);

    const std::string hello_id = "3f9d2c1e-8b4a-4c3e-9a2d-7f1e5b6c8d90";
    PUREBE_ASSERT(
        client1.send_text(make_hello_json(hello_id, "peer-1", "1.0.0", "s3cret-token",
                                          std::vector<std::string>{"command_streaming"})));

    const auto ack_raw = client1.recv_frame();
    PUREBE_ASSERT(ack_raw.has_value() && ack_raw->opcode == 0x1U);
    const Frame ack_frame = FrameCodec::parse_wire(ack_raw->payload);
    OutboundFrames::validate(ack_frame);
    PUREBE_ASSERT(ack_frame.type == "hello_ack");
    PUREBE_ASSERT(ack_frame.id == hello_id);
    const auto ack_body = OutboundFrames::parse_hello_ack(ack_frame);
    PUREBE_ASSERT(std::holds_alternative<HelloAckOkBody>(ack_body));
    const auto& ack_ok = std::get<HelloAckOkBody>(ack_body);
    PUREBE_ASSERT(ack_ok.server_id == "purebe-test-srv");
    PUREBE_ASSERT(ack_ok.version == "0.2.0");
    PUREBE_ASSERT(ack_ok.protocol_version == ProtocolVersions::kProtocolVersion);
    PUREBE_ASSERT(ack_ok.channel_bindings.size() == 2U);
    PUREBE_ASSERT(ack_ok.capabilities.has_value() && ack_ok.capabilities->size() == 1U);
    PUREBE_ASSERT((*ack_ok.capabilities)[0] == "command_streaming");
    PUREBE_ASSERT(server.established_count() == 1U);

    // 2. 协议层 ping -> pong（同时验证客户端分片帧重组）。
    const std::string ping_id = "11111111-2222-4333-8444-555555555555";
    const std::string ping_json = FrameCodec::encode(
        FrameCodec::make_request("ping", ping_id, to_json(PingBody{1700000123ULL})));
    const std::size_t half = ping_json.size() / 2U;
    PUREBE_ASSERT(client1.send_masked_frame(0x1U, ping_json.substr(0, half), false));
    PUREBE_ASSERT(client1.send_masked_frame(0x0U, ping_json.substr(half), true));

    const auto pong_raw = client1.recv_frame();
    PUREBE_ASSERT(pong_raw.has_value() && pong_raw->opcode == 0x1U);
    const Frame pong_frame = FrameCodec::parse_wire(pong_raw->payload);
    OutboundFrames::validate(pong_frame);
    PUREBE_ASSERT(pong_frame.type == "pong" && pong_frame.id == ping_id);
    PUREBE_ASSERT(OutboundFrames::parse_pong(pong_frame).timestamp == 1700000123ULL);

    // 3. RFC 6455 Ping 控制帧 -> Pong 控制帧。
    PUREBE_ASSERT(client1.send_ping("hb-payload"));
    const auto ctrl_pong = client1.recv_frame();
    PUREBE_ASSERT(ctrl_pong.has_value() && ctrl_pong->opcode == 0xAU);
    PUREBE_ASSERT(ctrl_pong->payload == "hb-payload");

    // 4. 分段命令输出（通过真实 WS 验证多帧 command_result）。
    const std::string cmd_id = "c0ffee00-0000-4000-8000-000000000099";
    const CommandBody cmd_body{.command = "long",
                               .source = {.channel = "114514", .user_id = "10001"}};
    PUREBE_ASSERT(client1.send_text(
        FrameCodec::encode(FrameCodec::make_request("command", cmd_id, to_json(cmd_body)))));

    std::vector<CommandResultOkBody> received_chunks;
    for (;;) {
        const auto chunk_raw = client1.recv_frame();
        PUREBE_ASSERT(chunk_raw.has_value() && chunk_raw->opcode == 0x1U);
        const Frame chunk_frame = FrameCodec::parse_wire(chunk_raw->payload);
        OutboundFrames::validate(chunk_frame);
        PUREBE_ASSERT(chunk_frame.type == "command_result" && chunk_frame.id == cmd_id);
        const auto parsed = OutboundFrames::parse_command_result(chunk_frame);
        PUREBE_ASSERT(std::holds_alternative<CommandResultOkBody>(parsed));
        const auto& ok = std::get<CommandResultOkBody>(parsed);
        received_chunks.push_back(ok);
        if (ok.is_final.value_or(true)) {
            break;
        }
    }
    PUREBE_ASSERT(received_chunks.size() > 1U);
    PUREBE_ASSERT(received_chunks.front().chunk_index == 0U);
    PUREBE_ASSERT(received_chunks.back().is_final == true);

    // 5. 连接第二个客户端，验证多客户端广播事件帧与优雅关停。
    TestWsClient client2;
    PUREBE_ASSERT(client2.connect_and_upgrade(port));
    const std::string hello2_id = "22222222-3333-4444-8555-666666666666";
    PUREBE_ASSERT(client2.send_text(make_hello_json(hello2_id, "peer-2", "1.0.0", "s3cret-token")));
    const auto ack2_raw = client2.recv_frame();
    PUREBE_ASSERT(ack2_raw.has_value() && ack2_raw->opcode == 0x1U);
    PUREBE_ASSERT(server.established_count() == 2U);

    const Frame chat_event = FrameCodec::make_event(
        "chat", to_json(GameChatBody{
                    .channel = "114514",
                    .player = {.player_name = "Steve", .player_uuid = std::nullopt},
                    .content = "hello all peers",
                    .meta = {},
                }));
    const std::size_t delivered = server.broadcast(chat_event);
    PUREBE_ASSERT(delivered == 2U);

    for (TestWsClient* c : {&client1, &client2}) {
        const auto ev_raw = c->recv_frame();
        PUREBE_ASSERT(ev_raw.has_value() && ev_raw->opcode == 0x1U);
        const Frame ev_frame = FrameCodec::parse_wire(ev_raw->payload);
        OutboundFrames::validate(ev_frame);
        PUREBE_ASSERT(ev_frame.type == "chat");
        PUREBE_ASSERT(OutboundFrames::parse_game_chat(ev_frame).content == "hello all peers");
    }

    // 优雅关停：客户端收到 Close 1001 "server shutdown"。
    server.stop();
    PUREBE_ASSERT(!server.is_running());
    PUREBE_ASSERT(server.bound_port() == 0);

    const auto close1 = client1.recv_frame();
    PUREBE_ASSERT(close1.has_value() && close1->opcode == 0x8U);
    PUREBE_ASSERT(close1->close_code == WsCloseCodes::kGoingAway);
    PUREBE_ASSERT(close1->close_reason == "server shutdown");
}

void test_auth_and_version_rejections() {
    RecordingLogger logger;
    TestHooks hooks;
    NativeWsServer server(logger, hooks);

    WsServerConfig config{};
    config.host = "127.0.0.1";
    config.port = 0;
    config.session.token = "correct-token";

    PUREBE_ASSERT(server.start(config));
    const std::uint16_t port = server.bound_port();

    // 1. 错误 token -> hello_ack AUTH_FAILED + Close 1008。
    {
        TestWsClient client;
        PUREBE_ASSERT(client.connect_and_upgrade(port));
        const std::string req_id = "123e4567-e89b-12d3-a456-426614174000";
        PUREBE_ASSERT(
            client.send_text(make_hello_json(req_id, "peer-bad-token", "1.0.0", "wrong")));

        const auto ack_raw = client.recv_frame();
        PUREBE_ASSERT(ack_raw.has_value() && ack_raw->opcode == 0x1U);
        const Frame ack_frame = FrameCodec::parse_wire(ack_raw->payload);
        OutboundFrames::validate(ack_frame);
        const auto ack = OutboundFrames::parse_hello_ack(ack_frame);
        PUREBE_ASSERT(std::holds_alternative<ErrorBody>(ack));
        const auto& err = std::get<ErrorBody>(ack);
        PUREBE_ASSERT(err.code == ErrorCodes::kAuthFailed);
        PUREBE_ASSERT(err.error == "auth failed");

        const auto close_frame = client.recv_frame();
        PUREBE_ASSERT(close_frame.has_value() && close_frame->opcode == 0x8U);
        PUREBE_ASSERT(close_frame->close_code == WsCloseCodes::kPolicyViolation);
    }

    // 2. 不兼容协议版本 2.0.0 -> hello_ack PROTOCOL_VERSION_MISMATCH + Close 1002。
    {
        TestWsClient client;
        PUREBE_ASSERT(client.connect_and_upgrade(port));
        const std::string req_id = "123e4567-e89b-12d3-a456-426614174001";
        PUREBE_ASSERT(
            client.send_text(make_hello_json(req_id, "peer-bad-ver", "2.0.0", "correct-token")));

        const auto ack_raw = client.recv_frame();
        PUREBE_ASSERT(ack_raw.has_value() && ack_raw->opcode == 0x1U);
        const Frame ack_frame = FrameCodec::parse_wire(ack_raw->payload);
        OutboundFrames::validate(ack_frame);
        const auto ack = OutboundFrames::parse_hello_ack(ack_frame);
        PUREBE_ASSERT(std::holds_alternative<ErrorBody>(ack));
        const auto& err = std::get<ErrorBody>(ack);
        PUREBE_ASSERT(err.code == ErrorCodes::kProtocolVersionMismatch);

        const auto close_frame = client.recv_frame();
        PUREBE_ASSERT(close_frame.has_value() && close_frame->opcode == 0x8U);
        PUREBE_ASSERT(close_frame->close_code == WsCloseCodes::kProtocolError);
    }

    server.stop();
}

void test_pre_handshake_rejection_and_max_frame_size() {
    RecordingLogger logger;
    TestHooks hooks;
    NativeWsServer server(logger, hooks);

    WsServerConfig config{};
    config.host = "127.0.0.1";
    config.port = 0;
    config.max_frame_size = 256U;
    config.session.hello_timeout_ms = 200U;

    PUREBE_ASSERT(server.start(config));
    const std::uint16_t port = server.bound_port();

    // 1. 未完成握手直接发 broadcast 被拒绝，且最终触发 hello timeout (1002)。
    {
        TestWsClient client;
        PUREBE_ASSERT(client.connect_and_upgrade(port));

        const Frame broadcast_frame =
            FrameCodec::make_event("broadcast", to_json(BroadcastBody{
                                                    .channel = "114514",
                                                    .content = "unauthorized broadcast",
                                                    .source = std::nullopt,
                                                    .level = std::nullopt,
                                                    .meta = {},
                                                }));
        PUREBE_ASSERT(client.send_text(FrameCodec::encode(broadcast_frame)));

        // 未握手前不得回执任何文本帧，等待 hello timeout 收到 Close 1002。
        const auto frame = client.recv_frame(1500);
        PUREBE_ASSERT(frame.has_value() && frame->opcode == 0x8U);
        PUREBE_ASSERT(frame->close_code == WsCloseCodes::kProtocolError);
        PUREBE_ASSERT(frame->close_reason == "hello timeout");
        PUREBE_ASSERT(server.established_count() == 0U);
        PUREBE_ASSERT(hooks.chat_count() == 0U);
    }

    // 2. 超过 max_frame_size 限制被拒绝并返回 Close 1009。
    {
        TestWsClient client;
        PUREBE_ASSERT(client.connect_and_upgrade(port));
        const std::string oversized(512U, 'A');
        PUREBE_ASSERT(client.send_text(oversized));

        const auto close_frame = client.recv_frame(1500);
        PUREBE_ASSERT(close_frame.has_value() && close_frame->opcode == 0x8U);
        PUREBE_ASSERT(close_frame->close_code == WsCloseCodes::kMessageTooBig);
    }

    server.stop();
}

} // namespace

int main() {
    test_constant_time_equals();
    test_command_output_chunker_utf8();
    test_handshake_ping_command_and_broadcast();
    test_auth_and_version_rejections();
    test_pre_handshake_rejection_and_max_frame_size();
    std::cout << "[PASS] test_ws_server\n";
    return 0;
}
