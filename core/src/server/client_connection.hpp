#pragma once

#include "kurobridge/purebe/core/server/peer_session.hpp"
#include "kurobridge/purebe/core/server/ws_server.hpp"
#include "socket_platform.hpp"
#include "ws_codec.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::server::detail {

// 单个客户端 TCP/WebSocket 连接封装（实现 WsConnection 供 PeerSession 调用）。
class ClientConnection final : public WsConnection {
  public:
    ClientConnection(SocketFd fd, const WsServerConfig& server_config, BusinessHooks& hooks,
                     KbLogger& logger);
    ~ClientConnection() override;

    void send_text(std::string_view text) override;
    void close(std::uint16_t code, std::string_view reason) override;
    [[nodiscard]] bool is_open() const noexcept override;

    [[nodiscard]] SocketFd fd() const noexcept {
        return fd_;
    }

    [[nodiscard]] bool has_pending_writes() const;
    [[nodiscard]] bool is_dead() const noexcept;
    [[nodiscard]] bool is_established() const noexcept;

    // 尝试冲刷写缓冲（I/O 线程在 POLLOUT 时调用）。
    void flush_writes();

    // 读取 socket 数据并推进 HTTP Upgrade 或 RFC 6455 帧解码（I/O 线程独占）。
    void on_readable();

    void check_timeouts(PeerSession::Clock::time_point now);
    void shutdown_for_server_stop();
    void finalize_close();

  private:
    void queue_raw_bytes(std::string bytes);
    void flush_locked();
    void reject_http_and_close(std::string response);
    void process_http_upgrade();
    void process_ws_frames();
    void dispatch_ws_frame(const ParsedWsFrame& frame);
    void deliver_data_message(WsOpcode opcode, std::string_view payload);
    void force_close_fd() noexcept;

    SocketFd fd_ = kInvalidSocket;
    const WsServerConfig& server_config_;
    std::size_t max_frame_size_ = 0;
    BusinessHooks& hooks_;
    KbLogger& logger_;

    std::atomic<bool> open_{true};
    std::atomic<bool> upgraded_{false};
    std::atomic<bool> dead_{false};

    mutable std::mutex write_mutex_;
    std::string send_buffer_;
    std::size_t send_offset_ = 0;
    bool close_frame_sent_ = false;
    bool close_after_flush_ = false;

    std::string recv_buffer_;
    bool fragmenting_ = false;
    WsOpcode fragment_opcode_ = WsOpcode::Text;
    std::string fragment_buffer_;

    std::unique_ptr<PeerSession> session_;
};

} // namespace kurobridge::purebe::core::server::detail
