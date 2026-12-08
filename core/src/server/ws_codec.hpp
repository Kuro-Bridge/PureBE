#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::server::detail {

enum class WsOpcode : std::uint8_t {
    Continuation = 0x0,
    Text = 0x1,
    Binary = 0x2,
    Close = 0x8,
    Ping = 0x9,
    Pong = 0xA,
};

enum class WsDecodeStatus {
    Ok,
    Incomplete,
    ProtocolError,
    MessageTooBig,
};

struct ParsedWsFrame {
    bool fin = true;
    WsOpcode opcode = WsOpcode::Text;
    std::string payload;
};

struct HttpUpgradeRequest {
    std::string path;
    std::string sec_websocket_key;
    std::vector<std::string> subprotocols;
};

struct HttpUpgradeResult {
    bool ok = false;
    int http_status = 400;
    std::string http_reason;
    std::string selected_subprotocol;
    std::string response_bytes;
};

// FIPS 180-4 SHA-1 摘要计算（用于 RFC 6455 Sec-WebSocket-Accept）。
[[nodiscard]] std::array<std::uint8_t, 20> sha1_digest(std::string_view input) noexcept;

// RFC 4648 Base64 编码。
[[nodiscard]] std::string base64_encode(const std::uint8_t* data, std::size_t size);

// 计算 RFC 6455 Sec-WebSocket-Accept 响应头值。
[[nodiscard]] std::string compute_websocket_accept(std::string_view sec_websocket_key);

// 解析并校验 HTTP Upgrade 握手请求，直接构造 101 或错误 HTTP 响应。
[[nodiscard]] HttpUpgradeResult handle_http_upgrade(std::string_view raw_http_headers,
                                                    std::string_view expected_path,
                                                    std::string_view required_subprotocol);

// 尝试从接收缓冲解码单个客户端 -> 服务端 RFC 6455 帧（强制要求 MASK=1）。
[[nodiscard]] WsDecodeStatus try_decode_client_frame(std::string_view buffer,
                                                     std::size_t max_frame_size,
                                                     ParsedWsFrame& out_frame,
                                                     std::size_t& consumed_bytes);

// 编码服务端 -> 客户端单个 RFC 6455 帧（FIN=1，不掩码）。
[[nodiscard]] std::string encode_server_frame(WsOpcode opcode, std::string_view payload);

// 编码服务端 -> 客户端 Close 控制帧（2 字节大端关闭码 + 截断至 123 字节的 reason）。
[[nodiscard]] std::string encode_close_frame(std::uint16_t code, std::string_view reason);

} // namespace kurobridge::purebe::core::server::detail
