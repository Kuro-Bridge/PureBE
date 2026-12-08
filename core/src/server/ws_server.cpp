#include "kurobridge/purebe/core/server/ws_server.hpp"

#include "ws_codec.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace kurobridge::purebe::core::server {

namespace {

constexpr std::size_t kMaxHttpHeaderBytes = 16U * 1024U;
constexpr std::size_t kDefaultMaxFrameSize = 1024U * 1024U;
constexpr int kPollTimeoutMs = 15;

#ifdef _WIN32
using SocketFd = SOCKET;
constexpr SocketFd kInvalidSocket = INVALID_SOCKET;
using PollFd = WSAPOLLFD;

void close_socket(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::closesocket(fd);
    }
}

void shutdown_write(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::shutdown(fd, SD_SEND);
    }
}

bool set_nonblocking(SocketFd fd) noexcept {
    u_long mode = 1;
    return ::ioctlsocket(fd, static_cast<long>(FIONBIO), &mode) == 0;
}

bool is_would_block() noexcept {
    const int err = ::WSAGetLastError();
    return err == WSAEWOULDBLOCK || err == WSAEINTR;
}

int poll_sockets(PollFd* fds, std::size_t count, int timeout_ms) noexcept {
    return ::WSAPoll(fds, static_cast<ULONG>(count), timeout_ms);
}

int send_raw(SocketFd fd, const char* data, std::size_t len) noexcept {
    const auto chunk = static_cast<int>(
        std::min<std::size_t>(len, static_cast<std::size_t>(std::numeric_limits<int>::max())));
    return ::send(fd, data, chunk, 0);
}

int recv_raw(SocketFd fd, char* buf, std::size_t len) noexcept {
    const auto chunk = static_cast<int>(
        std::min<std::size_t>(len, static_cast<std::size_t>(std::numeric_limits<int>::max())));
    return ::recv(fd, buf, chunk, 0);
}

class WsaInitializer {
  public:
    WsaInitializer() noexcept {
        WSADATA data{};
        initialized_ = (::WSAStartup(MAKEWORD(2, 2), &data) == 0);
    }

    ~WsaInitializer() {
        if (initialized_) {
            ::WSACleanup();
        }
    }

    [[nodiscard]] bool ok() const noexcept {
        return initialized_;
    }

  private:
    bool initialized_ = false;
};

bool ensure_socket_subsystem() noexcept {
    static const WsaInitializer kWsa;
    return kWsa.ok();
}

#else
using SocketFd = int;
constexpr SocketFd kInvalidSocket = -1;
using PollFd = struct pollfd;

void close_socket(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::close(fd);
    }
}

void shutdown_write(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::shutdown(fd, SHUT_WR);
    }
}

bool set_nonblocking(SocketFd fd) noexcept {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool is_would_block() noexcept {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

int poll_sockets(PollFd* fds, std::size_t count, int timeout_ms) noexcept {
    return ::poll(fds, static_cast<nfds_t>(count), timeout_ms);
}

ssize_t send_raw(SocketFd fd, const char* data, std::size_t len) noexcept {
#ifdef MSG_NOSIGNAL
    return ::send(fd, data, len, MSG_NOSIGNAL);
#else
    return ::send(fd, data, len, 0);
#endif
}

ssize_t recv_raw(SocketFd fd, char* buf, std::size_t len) noexcept {
    return ::recv(fd, buf, len, 0);
}

bool ensure_socket_subsystem() noexcept {
    return true;
}
#endif

bool resolve_ipv4_host(std::string_view host, in_addr& out_addr) noexcept {
    if (host.empty() || host == "0.0.0.0" || host == "*") {
        out_addr.s_addr = htonl(INADDR_ANY);
        return true;
    }
    if (host == "localhost") {
        out_addr.s_addr = htonl(INADDR_LOOPBACK);
        return true;
    }
    const std::string host_str(host);
    if (::inet_pton(AF_INET, host_str.c_str(), &out_addr) == 1) {
        return true;
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (::getaddrinfo(host_str.c_str(), nullptr, &hints, &res) != 0 || res == nullptr) {
        return false;
    }
    const auto* sin = reinterpret_cast<const sockaddr_in*>(res->ai_addr);
    out_addr = sin->sin_addr;
    ::freeaddrinfo(res);
    return true;
}

// 单个客户端 TCP/WebSocket 连接封装（实现 WsConnection 供 PeerSession 调用）。
class ClientConnection final : public WsConnection {
  public:
    ClientConnection(SocketFd fd, const WsServerConfig& server_config, BusinessHooks& hooks,
                     KbLogger& logger)
        : fd_(fd), server_config_(server_config),
          max_frame_size_(server_config.max_frame_size > 0 ? server_config.max_frame_size
                                                           : kDefaultMaxFrameSize),
          hooks_(hooks), logger_(logger) {}

    ~ClientConnection() override {
        force_close_fd();
    }

    void send_text(std::string_view text) override {
        if (!open_.load(std::memory_order_acquire)) {
            return;
        }
        queue_raw_bytes(detail::encode_server_frame(detail::WsOpcode::Text, text));
    }

    void close(std::uint16_t code, std::string_view reason) override {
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
            send_buffer_.append(detail::encode_close_frame(code, reason));
        }
        close_after_flush_ = true;
        flush_locked();
    }

    [[nodiscard]] bool is_open() const noexcept override {
        return open_.load(std::memory_order_acquire);
    }

    [[nodiscard]] SocketFd fd() const noexcept {
        return fd_;
    }

    [[nodiscard]] bool has_pending_writes() const {
        std::lock_guard<std::mutex> lock(write_mutex_);
        return send_offset_ < send_buffer_.size();
    }

    [[nodiscard]] bool is_dead() const noexcept {
        return dead_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool is_established() const noexcept {
        return upgraded_.load(std::memory_order_acquire) && session_ != nullptr &&
               session_->established();
    }

    // 尝试冲刷写缓冲（I/O 线程在 POLLOUT 时调用）。
    void flush_writes() {
        std::lock_guard<std::mutex> lock(write_mutex_);
        flush_locked();
    }

    // 读取 socket 数据并推进 HTTP Upgrade 或 RFC 6455 帧解码（I/O 线程独占）。
    void on_readable() {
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

    void check_timeouts(PeerSession::Clock::time_point now) {
        if (session_ != nullptr && !is_dead()) {
            session_->check_timeouts(now);
        }
    }

    void shutdown_for_server_stop() {
        if (session_ != nullptr) {
            session_->shutdown();
        } else {
            open_.store(false, std::memory_order_release);
            std::lock_guard<std::mutex> lock(write_mutex_);
            close_after_flush_ = true;
            flush_locked();
        }
    }

    void finalize_close() {
        open_.store(false, std::memory_order_release);
        dead_.store(true, std::memory_order_release);
        force_close_fd();
        if (session_ != nullptr) {
            session_->on_close();
        }
    }

  private:
    void queue_raw_bytes(std::string bytes) {
        std::lock_guard<std::mutex> lock(write_mutex_);
        if (fd_ == kInvalidSocket || dead_.load(std::memory_order_acquire)) {
            return;
        }
        send_buffer_.append(bytes);
        flush_locked();
    }

    void flush_locked() {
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

    void reject_http_and_close(std::string response) {
        open_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(write_mutex_);
        send_buffer_.append(response);
        close_after_flush_ = true;
        flush_locked();
    }

    void process_http_upgrade() {
        const std::size_t header_end = recv_buffer_.find("\r\n\r\n");
        if (header_end == std::string::npos) {
            return;
        }

        const std::string_view raw_headers(recv_buffer_.data(), header_end + 4U);
        const auto upgrade = detail::handle_http_upgrade(raw_headers, server_config_.path,
                                                         server_config_.subprotocol);
        recv_buffer_.erase(0, header_end + 4U);

        if (!upgrade.ok) {
            logger_.warn("拒绝 WebSocket HTTP 升级请求：HTTP " +
                         std::to_string(upgrade.http_status) + " " + upgrade.http_reason);
            reject_http_and_close(upgrade.response_bytes);
            return;
        }

        session_ = std::make_unique<PeerSession>(*this, server_config_.session, hooks_, logger_);
        upgraded_.store(true, std::memory_order_release);
        queue_raw_bytes(upgrade.response_bytes);
    }

    void process_ws_frames() {
        while (!recv_buffer_.empty() && !is_dead()) {
            detail::ParsedWsFrame frame{};
            std::size_t consumed = 0;
            const auto status =
                detail::try_decode_client_frame(recv_buffer_, max_frame_size_, frame, consumed);

            if (status == detail::WsDecodeStatus::Incomplete) {
                return;
            }
            if (status == detail::WsDecodeStatus::MessageTooBig) {
                logger_.warn("收到超过最大长度限制的 WebSocket 帧，关闭连接（1009）");
                close(WsCloseCodes::kMessageTooBig, "message too big");
                return;
            }
            if (status == detail::WsDecodeStatus::ProtocolError) {
                logger_.warn("收到非法 RFC 6455 帧，关闭连接（1002）");
                close(WsCloseCodes::kProtocolError, "protocol error");
                return;
            }

            recv_buffer_.erase(0, consumed);
            dispatch_ws_frame(frame);
        }
    }

    void dispatch_ws_frame(const detail::ParsedWsFrame& frame) {
        // 控制帧可在分片数据帧之间穿插处理。
        if (frame.opcode == detail::WsOpcode::Ping) {
            if (session_ != nullptr) {
                session_->on_activity();
            }
            if (open_.load(std::memory_order_acquire)) {
                queue_raw_bytes(detail::encode_server_frame(detail::WsOpcode::Pong, frame.payload));
            }
            return;
        }
        if (frame.opcode == detail::WsOpcode::Pong) {
            if (session_ != nullptr) {
                session_->on_activity();
            }
            return;
        }
        if (frame.opcode == detail::WsOpcode::Close) {
            close(WsCloseCodes::kNormal, "");
            return;
        }

        // 数据帧与分片重组。
        if (frame.opcode == detail::WsOpcode::Text || frame.opcode == detail::WsOpcode::Binary) {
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

        if (frame.opcode == detail::WsOpcode::Continuation) {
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

    void deliver_data_message(detail::WsOpcode opcode, std::string_view payload) {
        if (session_ == nullptr) {
            return;
        }
        if (opcode == detail::WsOpcode::Binary) {
            session_->on_activity();
            logger_.warn("收到二进制 WebSocket 帧，协议仅支持文本帧，丢弃");
            return;
        }
        session_->on_text_message(payload);
    }

    void force_close_fd() noexcept {
        std::lock_guard<std::mutex> lock(write_mutex_);
        if (fd_ != kInvalidSocket) {
            close_socket(fd_);
            fd_ = kInvalidSocket;
        }
    }

    SocketFd fd_ = kInvalidSocket;
    const WsServerConfig& server_config_;
    std::size_t max_frame_size_ = kDefaultMaxFrameSize;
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
    detail::WsOpcode fragment_opcode_ = detail::WsOpcode::Text;
    std::string fragment_buffer_;

    std::unique_ptr<PeerSession> session_;
};

} // namespace

// ---- NoopWsServer ----

bool NoopWsServer::start(const WsServerConfig& config) {
    if (running_) {
        return false;
    }
    last_config_ = config;
    running_ = true;
    return true;
}

void NoopWsServer::stop() {
    running_ = false;
}

bool NoopWsServer::is_running() const noexcept {
    return running_;
}

// ---- NativeWsServer ----

struct NativeWsServer::Impl {
    Impl(KbLogger& logger, BusinessHooks& hooks) : logger_(logger), hooks_(hooks) {}

    ~Impl() {
        stop();
    }

    bool start(const WsServerConfig& config) {
        if (running_.load(std::memory_order_acquire)) {
            logger_.warn("NativeWsServer 已处于运行状态，忽略重复启动");
            return false;
        }
        if (config.tls_enabled) {
            logger_.error("NativeWsServer 尚未接入 TLS，拒绝在 tls_enabled=true 时降级为明文启动");
            return false;
        }
        if (!ensure_socket_subsystem()) {
            logger_.error("初始化系统网络子系统失败");
            return false;
        }

        in_addr bind_addr{};
        if (!resolve_ipv4_host(config.host, bind_addr)) {
            logger_.error("无法解析监听地址：" + config.host);
            return false;
        }

        SocketFd listen_fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_fd == kInvalidSocket) {
            logger_.error("创建监听 socket 失败");
            return false;
        }

#ifndef _WIN32
        const int reuse = 1;
        ::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr = bind_addr;
        addr.sin_port = htons(config.port);

        if (::bind(listen_fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
            logger_.error("绑定监听地址失败：" + config.host + ":" + std::to_string(config.port));
            close_socket(listen_fd);
            return false;
        }

        sockaddr_in bound{};
#ifdef _WIN32
        int bound_len = sizeof(bound);
#else
        socklen_t bound_len = sizeof(bound);
#endif
        if (::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&bound), &bound_len) != 0) {
            logger_.error("获取实际绑定端口失败");
            close_socket(listen_fd);
            return false;
        }

        if (::listen(listen_fd, SOMAXCONN) != 0) {
            logger_.error("开启 socket 监听失败");
            close_socket(listen_fd);
            return false;
        }

        if (!set_nonblocking(listen_fd)) {
            logger_.error("设置监听 socket 为非阻塞模式失败");
            close_socket(listen_fd);
            return false;
        }

        config_ = config;
        listen_fd_ = listen_fd;
        bound_port_.store(ntohs(bound.sin_port), std::memory_order_release);
        stopping_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);

        io_thread_ = std::thread([this] { run_event_loop(); });

        logger_.info("NativeWsServer 已启动监听 ws://" + config_.host + ":" +
                     std::to_string(bound_port_.load(std::memory_order_acquire)) + config_.path);
        return true;
    }

    void stop() {
        if (!running_.exchange(false, std::memory_order_acq_rel)) {
            if (io_thread_.joinable()) {
                io_thread_.join();
            }
            return;
        }

        stopping_.store(true, std::memory_order_release);
        if (io_thread_.joinable()) {
            io_thread_.join();
        }
        bound_port_.store(0, std::memory_order_release);
        logger_.info("NativeWsServer 已优雅停止");
    }

    bool is_running() const noexcept {
        return running_.load(std::memory_order_acquire);
    }

    std::uint16_t bound_port() const noexcept {
        return bound_port_.load(std::memory_order_acquire);
    }

    std::size_t broadcast_text(std::string_view text) {
        std::vector<std::shared_ptr<ClientConnection>> snapshot;
        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            snapshot = connections_;
        }

        std::size_t delivered = 0;
        for (const auto& conn : snapshot) {
            if (conn->is_established() && conn->is_open()) {
                conn->send_text(text);
                ++delivered;
            }
        }
        if (delivered == 0) {
            logger_.debug("广播事件帧送达 0 个已就绪对端");
        }
        return delivered;
    }

    std::size_t established_count() const noexcept {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        std::size_t count = 0;
        for (const auto& conn : connections_) {
            if (conn->is_established() && !conn->is_dead()) {
                ++count;
            }
        }
        return count;
    }

  private:
    void accept_pending_clients() {
        for (;;) {
            sockaddr_in client_addr{};
#ifdef _WIN32
            int addr_len = sizeof(client_addr);
#else
            socklen_t addr_len = sizeof(client_addr);
#endif
            SocketFd client_fd =
                ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&client_addr), &addr_len);
            if (client_fd == kInvalidSocket) {
                if (is_would_block()) {
                    return;
                }
                return;
            }

            const int nodelay = 1;
            ::setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY,
                         reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

            if (!set_nonblocking(client_fd)) {
                close_socket(client_fd);
                continue;
            }

            auto conn = std::make_shared<ClientConnection>(client_fd, config_, hooks_, logger_);
            {
                std::lock_guard<std::mutex> lock(connections_mutex_);
                connections_.push_back(std::move(conn));
            }
        }
    }

    void reap_dead_connections() {
        std::vector<std::shared_ptr<ClientConnection>> dead_list;
        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            auto it = connections_.begin();
            while (it != connections_.end()) {
                if ((*it)->is_dead()) {
                    dead_list.push_back(std::move(*it));
                    it = connections_.erase(it);
                } else {
                    ++it;
                }
            }
        }

        for (const auto& conn : dead_list) {
            conn->finalize_close();
        }
    }

    void run_event_loop() {
        std::vector<PollFd> poll_fds;
        std::vector<std::shared_ptr<ClientConnection>> active_conns;
        std::vector<std::shared_ptr<ClientConnection>> polled_conns;

        while (!stopping_.load(std::memory_order_acquire)) {
            poll_fds.clear();
            active_conns.clear();
            polled_conns.clear();

            PollFd listen_pfd{};
            listen_pfd.fd = listen_fd_;
            listen_pfd.events = POLLIN;
            poll_fds.push_back(listen_pfd);

            {
                std::lock_guard<std::mutex> lock(connections_mutex_);
                active_conns = connections_;
            }

            for (const auto& conn : active_conns) {
                const SocketFd fd = conn->fd();
                if (conn->is_dead() || fd == kInvalidSocket) {
                    continue;
                }
                PollFd pfd{};
                pfd.fd = fd;
                pfd.events = POLLIN;
                if (conn->has_pending_writes()) {
                    pfd.events = static_cast<short>(pfd.events | POLLOUT);
                }
                poll_fds.push_back(pfd);
                polled_conns.push_back(conn);
            }

            const int ready = poll_sockets(poll_fds.data(), poll_fds.size(), kPollTimeoutMs);
            if (ready > 0) {
                if ((poll_fds[0].revents & POLLIN) != 0) {
                    accept_pending_clients();
                }

                for (std::size_t i = 0; i < polled_conns.size(); ++i) {
                    const short revents = poll_fds[i + 1U].revents;
                    const auto& conn = polled_conns[i];
                    if ((revents & POLLOUT) != 0) {
                        conn->flush_writes();
                    }
                    if ((revents & (POLLIN | POLLHUP)) != 0) {
                        conn->on_readable();
                    }
                    if ((revents & (POLLERR | POLLNVAL)) != 0) {
                        conn->finalize_close();
                    }
                }
            }

            const auto now = PeerSession::Clock::now();
            for (const auto& conn : active_conns) {
                conn->check_timeouts(now);
            }
            reap_dead_connections();
        }

        // 优雅关停：先逐会话发 Close 1001，再关闭监听端口与全部连接。
        std::vector<std::shared_ptr<ClientConnection>> remaining;
        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            remaining.swap(connections_);
        }
        for (const auto& conn : remaining) {
            conn->shutdown_for_server_stop();
            conn->finalize_close();
        }
        close_socket(listen_fd_);
        listen_fd_ = kInvalidSocket;
    }

    KbLogger& logger_;
    BusinessHooks& hooks_;
    WsServerConfig config_{};
    SocketFd listen_fd_ = kInvalidSocket;
    std::atomic<std::uint16_t> bound_port_{0};
    std::atomic<bool> running_{false};
    std::atomic<bool> stopping_{false};
    std::thread io_thread_;

    mutable std::mutex connections_mutex_;
    std::vector<std::shared_ptr<ClientConnection>> connections_;
};

NativeWsServer::NativeWsServer(KbLogger& logger, BusinessHooks& hooks)
    : impl_(std::make_unique<Impl>(logger, hooks)) {}

NativeWsServer::~NativeWsServer() = default;

bool NativeWsServer::start(const WsServerConfig& config) {
    return impl_->start(config);
}

void NativeWsServer::stop() {
    impl_->stop();
}

bool NativeWsServer::is_running() const noexcept {
    return impl_->is_running();
}

std::uint16_t NativeWsServer::bound_port() const noexcept {
    return impl_->bound_port();
}

std::size_t NativeWsServer::broadcast_text(std::string_view text) {
    return impl_->broadcast_text(text);
}

std::size_t NativeWsServer::established_count() const noexcept {
    return impl_->established_count();
}

} // namespace kurobridge::purebe::core::server
