#include "kurobridge/purebe/core/server/ws_server.hpp"

#include "client_connection.hpp"
#include "socket_platform.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace kurobridge::purebe::core::server {

namespace {

constexpr int kPollTimeoutMs = 15;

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
        if (!detail::ensure_socket_subsystem()) {
            logger_.error("初始化系统网络子系统失败");
            return false;
        }

        in_addr bind_addr{};
        if (!detail::resolve_ipv4_host(config.host, bind_addr)) {
            logger_.error("无法解析监听地址：" + config.host);
            return false;
        }

        detail::SocketFd listen_fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_fd == detail::kInvalidSocket) {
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
            detail::close_socket(listen_fd);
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
            detail::close_socket(listen_fd);
            return false;
        }

        if (::listen(listen_fd, SOMAXCONN) != 0) {
            logger_.error("开启 socket 监听失败");
            detail::close_socket(listen_fd);
            return false;
        }

        if (!detail::set_nonblocking(listen_fd)) {
            logger_.error("设置监听 socket 为非阻塞模式失败");
            detail::close_socket(listen_fd);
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
        std::vector<std::shared_ptr<detail::ClientConnection>> snapshot;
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
            detail::SocketFd client_fd =
                ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&client_addr), &addr_len);
            if (client_fd == detail::kInvalidSocket) {
                if (detail::is_would_block()) {
                    return;
                }
                return;
            }

            const int nodelay = 1;
            ::setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY,
                         reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

            if (!detail::set_nonblocking(client_fd)) {
                detail::close_socket(client_fd);
                continue;
            }

            auto conn =
                std::make_shared<detail::ClientConnection>(client_fd, config_, hooks_, logger_);
            {
                std::lock_guard<std::mutex> lock(connections_mutex_);
                connections_.push_back(std::move(conn));
            }
        }
    }

    void reap_dead_connections() {
        std::vector<std::shared_ptr<detail::ClientConnection>> dead_list;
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
        std::vector<detail::PollFd> poll_fds;
        std::vector<std::shared_ptr<detail::ClientConnection>> active_conns;
        std::vector<std::shared_ptr<detail::ClientConnection>> polled_conns;

        while (!stopping_.load(std::memory_order_acquire)) {
            poll_fds.clear();
            active_conns.clear();
            polled_conns.clear();

            detail::PollFd listen_pfd{};
            listen_pfd.fd = listen_fd_;
            listen_pfd.events = POLLIN;
            poll_fds.push_back(listen_pfd);

            {
                std::lock_guard<std::mutex> lock(connections_mutex_);
                active_conns = connections_;
            }

            for (const auto& conn : active_conns) {
                const detail::SocketFd fd = conn->fd();
                if (conn->is_dead() || fd == detail::kInvalidSocket) {
                    continue;
                }
                detail::PollFd pfd{};
                pfd.fd = fd;
                pfd.events = POLLIN;
                if (conn->has_pending_writes()) {
                    pfd.events = static_cast<short>(pfd.events | POLLOUT);
                }
                poll_fds.push_back(pfd);
                polled_conns.push_back(conn);
            }

            const int ready =
                detail::poll_sockets(poll_fds.data(), poll_fds.size(), kPollTimeoutMs);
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
        std::vector<std::shared_ptr<detail::ClientConnection>> remaining;
        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            remaining.swap(connections_);
        }
        for (const auto& conn : remaining) {
            conn->shutdown_for_server_stop();
            conn->finalize_close();
        }
        detail::close_socket(listen_fd_);
        listen_fd_ = detail::kInvalidSocket;
    }

    KbLogger& logger_;
    BusinessHooks& hooks_;
    WsServerConfig config_{};
    detail::SocketFd listen_fd_ = detail::kInvalidSocket;
    std::atomic<std::uint16_t> bound_port_{0};
    std::atomic<bool> running_{false};
    std::atomic<bool> stopping_{false};
    std::thread io_thread_;

    mutable std::mutex connections_mutex_;
    std::vector<std::shared_ptr<detail::ClientConnection>> connections_;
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
