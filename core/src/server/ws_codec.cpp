#include "ws_codec.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::server::detail {

namespace {

constexpr std::string_view kWebSocketGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

std::uint32_t rotl32(std::uint32_t value, unsigned int bits) noexcept {
    return (value << bits) | (value >> (32U - bits));
}

std::string_view trim_ascii(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' ||
                             text.front() == '\n')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' ||
                             text.back() == '\n')) {
        text.remove_suffix(1);
    }
    return text;
}

std::string to_lower_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool contains_token_icase(std::string_view header_value, std::string_view expected_lower) {
    std::size_t pos = 0;
    while (pos <= header_value.size()) {
        const std::size_t comma = header_value.find(',', pos);
        const std::string_view token =
            trim_ascii(comma == std::string_view::npos ? header_value.substr(pos)
                                                       : header_value.substr(pos, comma - pos));
        if (to_lower_ascii(token) == expected_lower) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1;
    }
    return false;
}

std::string_view normalize_path(std::string_view raw_path) noexcept {
    const std::size_t qpos = raw_path.find('?');
    if (qpos != std::string_view::npos) {
        raw_path = raw_path.substr(0, qpos);
    }
    while (raw_path.size() > 1 && raw_path.back() == '/') {
        raw_path.remove_suffix(1);
    }
    return raw_path;
}

std::string make_http_error_response(int status, std::string_view reason) {
    return "HTTP/1.1 " + std::to_string(status) + " " + std::string(reason) +
           "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
}

bool is_known_opcode(std::uint8_t op) noexcept {
    return op == 0x0U || op == 0x1U || op == 0x2U || op == 0x8U || op == 0x9U || op == 0xAU;
}

bool is_control_opcode(std::uint8_t op) noexcept {
    return (op & 0x08U) != 0U;
}

} // namespace

std::array<std::uint8_t, 20> sha1_digest(std::string_view input) noexcept {
    std::uint32_t h0 = 0x67452301U;
    std::uint32_t h1 = 0xEFCDAB89U;
    std::uint32_t h2 = 0x98BADCFEU;
    std::uint32_t h3 = 0x10325476U;
    std::uint32_t h4 = 0xC3D2E1F0U;

    const std::uint64_t bit_len = static_cast<std::uint64_t>(input.size()) * 8ULL;

    // 构造填充后的消息字节流：原消息 + 0x80 + 若干 0x00 + 8 字节大端 bit_len，总长为 64 的倍数。
    const std::size_t padded_len = ((input.size() + 9U + 63U) / 64U) * 64U;
    std::vector<std::uint8_t> buffer(padded_len, 0U);
    for (std::size_t i = 0; i < input.size(); ++i) {
        buffer[i] = static_cast<std::uint8_t>(input[i]);
    }
    buffer[input.size()] = 0x80U;
    for (std::size_t i = 0; i < 8; ++i) {
        buffer[padded_len - 1U - i] = static_cast<std::uint8_t>((bit_len >> (i * 8U)) & 0xFFU);
    }

    for (std::size_t chunk = 0; chunk < padded_len; chunk += 64U) {
        std::array<std::uint32_t, 80> w{};
        for (std::size_t i = 0; i < 16U; ++i) {
            const std::size_t idx = chunk + i * 4U;
            w[i] = (static_cast<std::uint32_t>(buffer[idx]) << 24U) |
                   (static_cast<std::uint32_t>(buffer[idx + 1U]) << 16U) |
                   (static_cast<std::uint32_t>(buffer[idx + 2U]) << 8U) |
                   static_cast<std::uint32_t>(buffer[idx + 3U]);
        }
        for (std::size_t i = 16U; i < 80U; ++i) {
            w[i] = rotl32(w[i - 3U] ^ w[i - 8U] ^ w[i - 14U] ^ w[i - 16U], 1U);
        }

        std::uint32_t a = h0;
        std::uint32_t b = h1;
        std::uint32_t c = h2;
        std::uint32_t d = h3;
        std::uint32_t e = h4;

        for (std::size_t i = 0; i < 80U; ++i) {
            std::uint32_t f = 0;
            std::uint32_t k = 0;
            if (i < 20U) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999U;
            } else if (i < 40U) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1U;
            } else if (i < 60U) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCU;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6U;
            }

            const std::uint32_t temp = rotl32(a, 5U) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl32(b, 30U);
            b = a;
            a = temp;
        }

        h0 += a;
        h1 += b;
        h2 += c;
        h3 += d;
        h4 += e;
    }

    std::array<std::uint8_t, 20> digest{};
    const std::array<std::uint32_t, 5> state = {h0, h1, h2, h3, h4};
    for (std::size_t i = 0; i < 5U; ++i) {
        digest[i * 4U + 0U] = static_cast<std::uint8_t>((state[i] >> 24U) & 0xFFU);
        digest[i * 4U + 1U] = static_cast<std::uint8_t>((state[i] >> 16U) & 0xFFU);
        digest[i * 4U + 2U] = static_cast<std::uint8_t>((state[i] >> 8U) & 0xFFU);
        digest[i * 4U + 3U] = static_cast<std::uint8_t>(state[i] & 0xFFU);
    }
    return digest;
}

std::string base64_encode(const std::uint8_t* data, std::size_t size) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::string out;
    out.reserve(((size + 2U) / 3U) * 4U);

    std::size_t i = 0;
    while (i + 3U <= size) {
        const std::uint32_t triple = (static_cast<std::uint32_t>(data[i]) << 16U) |
                                     (static_cast<std::uint32_t>(data[i + 1U]) << 8U) |
                                     static_cast<std::uint32_t>(data[i + 2U]);
        out.push_back(kAlphabet[(triple >> 18U) & 0x3FU]);
        out.push_back(kAlphabet[(triple >> 12U) & 0x3FU]);
        out.push_back(kAlphabet[(triple >> 6U) & 0x3FU]);
        out.push_back(kAlphabet[triple & 0x3FU]);
        i += 3U;
    }

    const std::size_t rem = size - i;
    if (rem == 1U) {
        const std::uint32_t val = static_cast<std::uint32_t>(data[i]) << 16U;
        out.push_back(kAlphabet[(val >> 18U) & 0x3FU]);
        out.push_back(kAlphabet[(val >> 12U) & 0x3FU]);
        out.push_back('=');
        out.push_back('=');
    } else if (rem == 2U) {
        const std::uint32_t val = (static_cast<std::uint32_t>(data[i]) << 16U) |
                                  (static_cast<std::uint32_t>(data[i + 1U]) << 8U);
        out.push_back(kAlphabet[(val >> 18U) & 0x3FU]);
        out.push_back(kAlphabet[(val >> 12U) & 0x3FU]);
        out.push_back(kAlphabet[(val >> 6U) & 0x3FU]);
        out.push_back('=');
    }

    return out;
}

std::string compute_websocket_accept(std::string_view sec_websocket_key) {
    std::string combined;
    combined.reserve(sec_websocket_key.size() + kWebSocketGuid.size());
    combined.append(sec_websocket_key);
    combined.append(kWebSocketGuid);
    const auto digest = sha1_digest(combined);
    return base64_encode(digest.data(), digest.size());
}

HttpUpgradeResult handle_http_upgrade(std::string_view raw_http_headers,
                                      std::string_view expected_path,
                                      std::string_view required_subprotocol) {
    HttpUpgradeResult result{};

    const std::size_t first_crlf = raw_http_headers.find("\r\n");
    if (first_crlf == std::string_view::npos) {
        result.http_status = 400;
        result.http_reason = "Bad Request";
        result.response_bytes = make_http_error_response(400, "Bad Request");
        return result;
    }

    // 解析请求行：GET <target> HTTP/1.1
    const std::string_view request_line = raw_http_headers.substr(0, first_crlf);
    const std::size_t sp1 = request_line.find(' ');
    const std::size_t sp2 =
        sp1 == std::string_view::npos ? std::string_view::npos : request_line.find(' ', sp1 + 1U);
    if (sp1 == std::string_view::npos || sp2 == std::string_view::npos) {
        result.http_status = 400;
        result.http_reason = "Bad Request";
        result.response_bytes = make_http_error_response(400, "Bad Request");
        return result;
    }

    const std::string_view method = request_line.substr(0, sp1);
    const std::string_view target = request_line.substr(sp1 + 1U, sp2 - sp1 - 1U);
    const std::string_view http_version = request_line.substr(sp2 + 1U);
    if (method != "GET" || http_version.substr(0, 7) != "HTTP/1.") {
        result.http_status = 400;
        result.http_reason = "Bad Request";
        result.response_bytes = make_http_error_response(400, "Bad Request");
        return result;
    }

    // 路径匹配（忽略 query 参数与末尾多余斜杠）。
    const std::string_view req_path = normalize_path(target);
    const std::string_view exp_path = normalize_path(expected_path);
    if (!exp_path.empty() && req_path != exp_path) {
        result.http_status = 404;
        result.http_reason = "Not Found";
        result.response_bytes = make_http_error_response(404, "Not Found");
        return result;
    }

    bool has_upgrade_ws = false;
    bool has_connection_upgrade = false;
    bool has_version_13 = false;
    std::string ws_key;
    std::vector<std::string> client_protocols;

    std::size_t pos = first_crlf + 2U;
    while (pos < raw_http_headers.size()) {
        const std::size_t line_end = raw_http_headers.find("\r\n", pos);
        const std::string_view line = line_end == std::string_view::npos
                                          ? raw_http_headers.substr(pos)
                                          : raw_http_headers.substr(pos, line_end - pos);
        if (line.empty()) {
            break;
        }
        const std::size_t colon = line.find(':');
        if (colon != std::string_view::npos) {
            const std::string name = to_lower_ascii(trim_ascii(line.substr(0, colon)));
            const std::string_view value = trim_ascii(line.substr(colon + 1U));
            if (name == "upgrade") {
                has_upgrade_ws = contains_token_icase(value, "websocket");
            } else if (name == "connection") {
                has_connection_upgrade = contains_token_icase(value, "upgrade");
            } else if (name == "sec-websocket-version") {
                has_version_13 = (value == "13");
            } else if (name == "sec-websocket-key") {
                ws_key = std::string(value);
            } else if (name == "sec-websocket-protocol") {
                std::size_t p = 0;
                while (p <= value.size()) {
                    const std::size_t comma = value.find(',', p);
                    const std::string_view proto =
                        trim_ascii(comma == std::string_view::npos ? value.substr(p)
                                                                   : value.substr(p, comma - p));
                    if (!proto.empty()) {
                        client_protocols.emplace_back(proto);
                    }
                    if (comma == std::string_view::npos) {
                        break;
                    }
                    p = comma + 1U;
                }
            }
        }
        if (line_end == std::string_view::npos) {
            break;
        }
        pos = line_end + 2U;
    }

    if (!has_upgrade_ws || !has_connection_upgrade || !has_version_13 || ws_key.empty()) {
        result.http_status = 400;
        result.http_reason = "Bad Request";
        result.response_bytes = make_http_error_response(400, "Bad Request");
        return result;
    }

    if (!required_subprotocol.empty()) {
        const bool matched = std::find(client_protocols.begin(), client_protocols.end(),
                                       required_subprotocol) != client_protocols.end();
        if (!matched) {
            result.http_status = 400;
            result.http_reason = "Bad Request";
            result.response_bytes = make_http_error_response(400, "Bad Request");
            return result;
        }
        result.selected_subprotocol = std::string(required_subprotocol);
    }

    const std::string accept_key = compute_websocket_accept(ws_key);
    result.ok = true;
    result.http_status = 101;
    result.http_reason = "Switching Protocols";
    result.response_bytes = "HTTP/1.1 101 Switching Protocols\r\n"
                            "Upgrade: websocket\r\n"
                            "Connection: Upgrade\r\n"
                            "Sec-WebSocket-Accept: " +
                            accept_key + "\r\n";
    if (!result.selected_subprotocol.empty()) {
        result.response_bytes += "Sec-WebSocket-Protocol: " + result.selected_subprotocol + "\r\n";
    }
    result.response_bytes += "\r\n";
    return result;
}

WsDecodeStatus try_decode_client_frame(std::string_view buffer, std::size_t max_frame_size,
                                       ParsedWsFrame& out_frame, std::size_t& consumed_bytes) {
    consumed_bytes = 0;
    if (buffer.size() < 2U) {
        return WsDecodeStatus::Incomplete;
    }

    const auto b0 = static_cast<std::uint8_t>(buffer[0]);
    const auto b1 = static_cast<std::uint8_t>(buffer[1]);

    const bool fin = (b0 & 0x80U) != 0U;
    const std::uint8_t rsv = b0 & 0x70U;
    const std::uint8_t opcode_raw = b0 & 0x0FU;
    const bool masked = (b1 & 0x80U) != 0U;
    const std::uint8_t len7 = b1 & 0x7FU;

    if (rsv != 0U || !is_known_opcode(opcode_raw) || !masked) {
        return WsDecodeStatus::ProtocolError;
    }
    if (is_control_opcode(opcode_raw) && (!fin || len7 > 125U)) {
        return WsDecodeStatus::ProtocolError;
    }

    std::size_t offset = 2U;
    std::uint64_t payload_len = len7;
    if (len7 == 126U) {
        if (buffer.size() < offset + 2U) {
            return WsDecodeStatus::Incomplete;
        }
        payload_len =
            (static_cast<std::uint64_t>(static_cast<std::uint8_t>(buffer[offset])) << 8U) |
            static_cast<std::uint64_t>(static_cast<std::uint8_t>(buffer[offset + 1U]));
        offset += 2U;
    } else if (len7 == 127U) {
        if (buffer.size() < offset + 8U) {
            return WsDecodeStatus::Incomplete;
        }
        if ((static_cast<std::uint8_t>(buffer[offset]) & 0x80U) != 0U) {
            return WsDecodeStatus::ProtocolError;
        }
        payload_len = 0;
        for (std::size_t i = 0; i < 8U; ++i) {
            payload_len = (payload_len << 8U) |
                          static_cast<std::uint64_t>(static_cast<std::uint8_t>(buffer[offset + i]));
        }
        offset += 8U;
    }

    if (payload_len > static_cast<std::uint64_t>(max_frame_size)) {
        return WsDecodeStatus::MessageTooBig;
    }

    const std::size_t header_and_mask = offset + 4U;
    if (buffer.size() < header_and_mask) {
        return WsDecodeStatus::Incomplete;
    }
    const auto payload_size = static_cast<std::size_t>(payload_len);
    if (buffer.size() - header_and_mask < payload_size) {
        return WsDecodeStatus::Incomplete;
    }

    const std::array<std::uint8_t, 4> mask = {
        static_cast<std::uint8_t>(buffer[offset]),
        static_cast<std::uint8_t>(buffer[offset + 1U]),
        static_cast<std::uint8_t>(buffer[offset + 2U]),
        static_cast<std::uint8_t>(buffer[offset + 3U]),
    };
    offset += 4U;

    out_frame.fin = fin;
    out_frame.opcode = static_cast<WsOpcode>(opcode_raw);
    out_frame.payload.resize(payload_size);
    for (std::size_t i = 0; i < payload_size; ++i) {
        const auto byte = static_cast<std::uint8_t>(buffer[offset + i]);
        out_frame.payload[i] = static_cast<char>(byte ^ mask[i & 3U]);
    }

    consumed_bytes = offset + payload_size;
    return WsDecodeStatus::Ok;
}

std::string encode_server_frame(WsOpcode opcode, std::string_view payload) {
    std::string out;
    out.reserve(payload.size() + 10U);

    const auto b0 = static_cast<std::uint8_t>(0x80U | static_cast<std::uint8_t>(opcode));
    out.push_back(static_cast<char>(b0));

    const std::size_t len = payload.size();
    if (len <= 125U) {
        out.push_back(static_cast<char>(static_cast<std::uint8_t>(len)));
    } else if (len <= 65535U) {
        out.push_back(static_cast<char>(126U));
        out.push_back(static_cast<char>(static_cast<std::uint8_t>((len >> 8U) & 0xFFU)));
        out.push_back(static_cast<char>(static_cast<std::uint8_t>(len & 0xFFU)));
    } else {
        out.push_back(static_cast<char>(127U));
        const auto len64 = static_cast<std::uint64_t>(len);
        for (int shift = 56; shift >= 0; shift -= 8) {
            out.push_back(static_cast<char>(static_cast<std::uint8_t>((len64 >> shift) & 0xFFU)));
        }
    }

    out.append(payload);
    return out;
}

std::string encode_close_frame(std::uint16_t code, std::string_view reason) {
    constexpr std::size_t kMaxReasonBytes = 123U; // RFC 6455 控制帧总负载上限 125 - 2 字节关闭码
    const std::string_view truncated =
        reason.size() <= kMaxReasonBytes ? reason : reason.substr(0, kMaxReasonBytes);

    std::string payload;
    payload.reserve(2U + truncated.size());
    payload.push_back(static_cast<char>(static_cast<std::uint8_t>((code >> 8U) & 0xFFU)));
    payload.push_back(static_cast<char>(static_cast<std::uint8_t>(code & 0xFFU)));
    payload.append(truncated);
    return encode_server_frame(WsOpcode::Close, payload);
}

} // namespace kurobridge::purebe::core::server::detail
