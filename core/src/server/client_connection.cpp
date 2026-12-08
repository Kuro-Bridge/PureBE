#include "client_connection.hpp"

#include <utility>

namespace kurobridge::purebe::core::server::detail {

namespace {

constexpr std::size_t kMaxHttpHeaderBytes = 16U * 1024U;
constexpr std::size_t kDefaultMaxFrameSize = 1024U * 1024U;

} // namespace

ClientConnection::ClientConnection(SocketFd fd, const WsServerConfig& server_config,
                                   BusinessHooks& hooks, KbLogger& logger)
    : fd_(fd), server_config_(server_config),
      max_frame_size_(server_config.max_frame_size > 0 ? server_config.max_frame_size
                                                       : kDefaultMaxFrameSize),
      hooks_(hooks), logger_(logger) {}

ClientConnection::~ClientConnection() {
    force_close_fd();
}

void ClientConnection::send_text(std::string_view text) {
    if (!open_.load(std::memory_order_acquire)) {
        return;
    }
    queue_raw_bytes(encode_server_frame(WsOpcode::Text, text));
}

void ClientConnection::close(std::uint16_t code, std::string_view reason) {
    const bool was_open = open_.exchange(false, std::memory_order_acq_rel);
    if (!was_open) {
        return;
    }
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (fd_ == kInvalidSocket) {
        return;
    }
    if (!close_frame_sent_) {
        close_frame_sent_ = true;
        send_buffer_.append(encode_close_frame(code, reason));
    }
    close_after_flush_ = true;
    flush_locked();
}

bool ClientConnection::is_open() const noexcept {
    return open_.load(std::memory_order_acquire);
}

bool ClientConnection::has_pending_writes() const {
    std::lock_guard<std::mutex> lock(write_mutex_);
    return send_offset_ < send_buffer_.size();
}

bool ClientConnection::is_dead() const noexcept {
    return dead_.load(std::memory_order_acquire);
}

bool ClientConnection::is_established() const noexcept {
    return upgraded_.load(std::memory_order_acquire) && session_ != nullptr &&
           session_->established();
}

void ClientConnection::flush_writes() {
    std::lock_guard<std::mutex> lock(write_mutex_);
    flush_locked();
}

void ClientConnection::on_readable() {
    if (is_dead()) {
        return;
    }

    char chunk[4096];
    for (;;) {
        const auto n = recv_raw(fd_, chunk, sizeof(chunk));
        if (n > 0) {
            recv_buffer_.append(chunk, static_cast<std::size_t>(n));
            if (!upgraded_.load(std::memory_order_acquire) &&
                recv_buffer_.size() > kMaxHttpHeaderBytes) {
                reject_http_and_close("HTTP/1.1 400 Bad Request\r\nConnection: "
                                      "close\r\nContent-Length: 0\r\n\r\n");
                return;
            }
        } else if (n == 0) {
            // 对端正常关闭写端。
            dead_.store(true, std::memory_order_release);
            open_.store(false, std::memory_order_release);
            return;
        } else {
            if (is_would_block()) {
                break;
            }
            dead_.store(true, std::memory_order_release);
            open_.store(false, std::memory_order_release);
            return;
        }
    }

    if (!upgraded_.load(std::memory_order_acquire)) {
        process_http_upgrade();
    }
    if (upgraded_.load(std::memory_order_acquire) && !is_dead()) {
        process_ws_frames();
    }
}

void ClientConnection::check_timeouts(PeerSession::Clock::time_point now) {
    if (session_ != nullptr && !is_dead()) {
        session_->check_timeouts(now);
    }
}

void ClientConnection::shutdown_for_server_stop() {
    if (session_ != nullptr) {
        session_->shutdown();
    } else {
        open_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(write_mutex_);
        close_after_flush_ = true;
        flush_locked();
    }
}

void ClientConnection::finalize_close() {
    open_.store(false, std::memory_order_release);
    dead_.store(true, std::memory_order_release);
    force_close_fd();
    if (session_ != nullptr) {
        session_->on_close();
    }
}

void ClientConnection::queue_raw_bytes(std::string bytes) {
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (fd_ == kInvalidSocket || dead_.load(std::memory_order_acquire)) {
        return;
    }
    send_buffer_.append(bytes);
    flush_locked();
}

void ClientConnection::flush_locked() {
    while (send_offset_ < send_buffer_.size() && fd_ != kInvalidSocket) {
        const std::size_t remaining = send_buffer_.size() - send_offset_;
        const auto sent = send_raw(fd_, send_buffer_.data() + send_offset_, remaining);
        if (sent > 0) {
            send_offset_ += static_cast<std::size_t>(sent);
        } else {
            if (is_would_block()) {
                return;
            }
            dead_.store(true, std::memory_order_release);
            open_.store(false, std::memory_order_release);
            return;
        }
    }

    if (send_offset_ >= send_buffer_.size()) {
        send_buffer_.clear();
        send_offset_ = 0;
        if (close_after_flush_) {
            if (fd_ != kInvalidSocket) {
                shutdown_write(fd_);
            }
            dead_.store(true, std::memory_order_release);
        }
    }
}

void ClientConnection::reject_http_and_close(std::string response) {
    open_.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(write_mutex_);
    send_buffer_.append(response);
    close_after_flush_ = true;
    flush_locked();
}

void ClientConnection::process_http_upgrade() {
    const std::size_t header_end = recv_buffer_.find("\r\n\r\n");
    if (header_end == std::string::npos) {
        return;
    }

    const std::string_view raw_headers(recv_buffer_.data(), header_end + 4U);
    const auto upgrade =
        handle_http_upgrade(raw_headers, server_config_.path, server_config_.subprotocol);
    recv_buffer_.erase(0, header_end + 4U);

    if (!upgrade.ok) {
        logger_.warn("拒绝 WebSocket HTTP 升级请求：HTTP " + std::to_string(upgrade.http_status) +
                     " " + upgrade.http_reason);
        reject_http_and_close(upgrade.response_bytes);
        return;
    }

    session_ = std::make_unique<PeerSession>(*this, server_config_.session, hooks_, logger_);
    upgraded_.store(true, std::memory_order_release);
    queue_raw_bytes(upgrade.response_bytes);
}

void ClientConnection::process_ws_frames() {
    while (!recv_buffer_.empty() && !is_dead()) {
        ParsedWsFrame frame{};
        std::size_t consumed = 0;
        const auto status = try_decode_client_frame(recv_buffer_, max_frame_size_, frame, consumed);

        if (status == WsDecodeStatus::Incomplete) {
            return;
        }
        if (status == WsDecodeStatus::MessageTooBig) {
            logger_.warn("收到超过最大长度限制的 WebSocket 帧，关闭连接（1009）");
            close(WsCloseCodes::kMessageTooBig, "message too big");
            return;
        }
        if (status == WsDecodeStatus::ProtocolError) {
            logger_.warn("收到非法 RFC 6455 帧，关闭连接（1002）");
            close(WsCloseCodes::kProtocolError, "protocol error");
            return;
        }

        recv_buffer_.erase(0, consumed);
        dispatch_ws_frame(frame);
    }
}

void ClientConnection::dispatch_ws_frame(const ParsedWsFrame& frame) {
    // 控制帧可在分片数据帧之间穿插处理。
    if (frame.opcode == WsOpcode::Ping) {
        if (session_ != nullptr) {
            session_->on_activity();
        }
        if (open_.load(std::memory_order_acquire)) {
            queue_raw_bytes(encode_server_frame(WsOpcode::Pong, frame.payload));
        }
        return;
    }
    if (frame.opcode == WsOpcode::Pong) {
        if (session_ != nullptr) {
            session_->on_activity();
        }
        return;
    }
    if (frame.opcode == WsOpcode::Close) {
        close(WsCloseCodes::kNormal, "");
        return;
    }

    // 数据帧与分片重组。
    if (frame.opcode == WsOpcode::Text || frame.opcode == WsOpcode::Binary) {
        if (fragmenting_) {
            logger_.warn("分片重组期间收到新的数据帧，关闭连接（1002）");
            close(WsCloseCodes::kProtocolError, "unexpected data frame during fragmentation");
            return;
        }
        if (frame.fin) {
            deliver_data_message(frame.opcode, frame.payload);
        } else {
            fragmenting_ = true;
            fragment_opcode_ = frame.opcode;
            fragment_buffer_ = frame.payload;
        }
        return;
    }

    if (frame.opcode == WsOpcode::Continuation) {
        if (!fragmenting_) {
            logger_.warn("未处于分片状态却收到续帧，关闭连接（1002）");
            close(WsCloseCodes::kProtocolError, "unexpected continuation frame");
            return;
        }
        if (fragment_buffer_.size() + frame.payload.size() > max_frame_size_) {
            logger_.warn("分片重组后超过最大帧长度限制，关闭连接（1009）");
            fragmenting_ = false;
            fragment_buffer_.clear();
            close(WsCloseCodes::kMessageTooBig, "message too big");
            return;
        }
        fragment_buffer_.append(frame.payload);
        if (frame.fin) {
            const auto opcode = fragment_opcode_;
            std::string complete = std::move(fragment_buffer_);
            fragment_buffer_.clear();
            fragmenting_ = false;
            deliver_data_message(opcode, complete);
        }
    }
}

void ClientConnection::deliver_data_message(WsOpcode opcode, std::string_view payload) {
    if (session_ == nullptr) {
        return;
    }
    if (opcode == WsOpcode::Binary) {
        session_->on_activity();
        logger_.warn("收到二进制 WebSocket 帧，协议仅支持文本帧，丢弃");
        return;
    }
    session_->on_text_message(payload);
}

void ClientConnection::force_close_fd() noexcept {
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (fd_ != kInvalidSocket) {
        close_socket(fd_);
        fd_ = kInvalidSocket;
    }
}

} // namespace kurobridge::purebe::core::server::detail
