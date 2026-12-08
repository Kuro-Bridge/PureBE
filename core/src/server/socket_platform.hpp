#pragma once

#include <algorithm>
#include <cstddef>
#include <limits>
#include <string>
#include <string_view>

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

namespace kurobridge::purebe::core::server::detail {

#ifdef _WIN32
using SocketFd = SOCKET;
inline constexpr SocketFd kInvalidSocket = INVALID_SOCKET;
using PollFd = WSAPOLLFD;

inline void close_socket(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::closesocket(fd);
    }
}

inline void shutdown_write(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::shutdown(fd, SD_SEND);
    }
}

inline bool set_nonblocking(SocketFd fd) noexcept {
    u_long mode = 1;
    return ::ioctlsocket(fd, static_cast<long>(FIONBIO), &mode) == 0;
}

inline bool is_would_block() noexcept {
    const int err = ::WSAGetLastError();
    return err == WSAEWOULDBLOCK || err == WSAEINTR;
}

inline int poll_sockets(PollFd* fds, std::size_t count, int timeout_ms) noexcept {
    return ::WSAPoll(fds, static_cast<ULONG>(count), timeout_ms);
}

inline int send_raw(SocketFd fd, const char* data, std::size_t len) noexcept {
    const auto chunk = static_cast<int>(
        std::min<std::size_t>(len, static_cast<std::size_t>(std::numeric_limits<int>::max())));
    return ::send(fd, data, chunk, 0);
}

inline int recv_raw(SocketFd fd, char* buf, std::size_t len) noexcept {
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

inline bool ensure_socket_subsystem() noexcept {
    static const WsaInitializer kWsa;
    return kWsa.ok();
}

#else
using SocketFd = int;
inline constexpr SocketFd kInvalidSocket = -1;
using PollFd = struct pollfd;

inline void close_socket(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::close(fd);
    }
}

inline void shutdown_write(SocketFd fd) noexcept {
    if (fd != kInvalidSocket) {
        ::shutdown(fd, SHUT_WR);
    }
}

inline bool set_nonblocking(SocketFd fd) noexcept {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

inline bool is_would_block() noexcept {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

inline int poll_sockets(PollFd* fds, std::size_t count, int timeout_ms) noexcept {
    return ::poll(fds, static_cast<nfds_t>(count), timeout_ms);
}

inline ssize_t send_raw(SocketFd fd, const char* data, std::size_t len) noexcept {
#ifdef MSG_NOSIGNAL
    return ::send(fd, data, len, MSG_NOSIGNAL);
#else
    return ::send(fd, data, len, 0);
#endif
}

inline ssize_t recv_raw(SocketFd fd, char* buf, std::size_t len) noexcept {
    return ::recv(fd, buf, len, 0);
}

inline bool ensure_socket_subsystem() noexcept {
    return true;
}
#endif

inline bool resolve_ipv4_host(std::string_view host, in_addr& out_addr) noexcept {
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

} // namespace kurobridge::purebe::core::server::detail
