#include "framebird/net/socket.hpp"

#include <cstring>
#include <format>
#include <string>

#if defined(_WIN32)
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
#include <sys/un.h>
#include <unistd.h>
#endif

namespace framebird::net {
namespace {

#if defined(_WIN32)
using RawSocket = SOCKET;
constexpr int kSocketError = SOCKET_ERROR;

int last_error() {
    return WSAGetLastError();
}

void close_raw(RawSocket s) {
    closesocket(s);
}

// Winsock must be initialised once per process before any socket call.
void ensure_initialized() {
    static const bool initialized = [] {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            throw NetError("WSAStartup failed");
        }
        return true;
    }();
    (void)initialized;
}
#else
using RawSocket = int;
constexpr int kSocketError = -1;

int last_error() {
    return errno;
}

void close_raw(RawSocket s) {
    ::close(s);
}

void ensure_initialized() {}
#endif

RawSocket raw(NativeSocket handle) {
    return static_cast<RawSocket>(handle);
}

NativeSocket wrap(RawSocket s) {
    return static_cast<NativeSocket>(s);
}

[[noreturn]] void throw_error(std::string_view what, int error = last_error()) {
    throw NetError(std::format("{} (error {})", what, error));
}

void set_blocking(RawSocket s, bool blocking) {
#if defined(_WIN32)
    u_long mode = blocking ? 0 : 1;
    ioctlsocket(s, FIONBIO, &mode);
#else
    const int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK));
#endif
}

// Waits for a non-blocking connect to finish. Returns 0 on success, else an error code.
int wait_for_connect(RawSocket s, std::chrono::milliseconds timeout) {
#if defined(_WIN32)
    // select() rather than WSAPoll(), which misses failed connects on older Windows 10 builds.
    fd_set writable;
    fd_set failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(s, &writable);
    FD_SET(s, &failed);
    timeval tv{static_cast<long>(timeout.count() / 1000), static_cast<long>((timeout.count() % 1000) * 1000)};
    const int ready = ::select(0, nullptr, &writable, &failed, &tv);
#else
    pollfd pfd{s, POLLOUT, 0};
    const int ready = ::poll(&pfd, 1, static_cast<int>(timeout.count()));
#endif
    if (ready == 0) {
        return -1;
    }
    if (ready < 0) {
        return last_error();
    }
    int error = 0;
    socklen_t length = sizeof(error);
    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length);
    return error;
}

} // namespace

Socket::~Socket() {
    close();
}

Socket::Socket(Socket&& other) noexcept : handle_(other.handle_) {
    other.handle_ = kInvalidSocket;
}

Socket& Socket::operator=(Socket&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        other.handle_ = kInvalidSocket;
    }
    return *this;
}

Socket Socket::connect_tcp(const std::string& host, uint16_t port, std::chrono::milliseconds timeout) {
    ensure_initialized();

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* results = nullptr;
    const std::string service = std::to_string(port);
    if (const int rc = getaddrinfo(host.c_str(), service.c_str(), &hints, &results); rc != 0) {
        throw NetError(std::format("could not resolve {} ({})", host, rc));
    }

    int error = 0;
    for (addrinfo* ai = results; ai != nullptr; ai = ai->ai_next) {
        const RawSocket s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (wrap(s) == kInvalidSocket) {
            error = last_error();
            continue;
        }

        set_blocking(s, false);
        ::connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
        error = wait_for_connect(s, timeout);
        if (error == 0) {
            set_blocking(s, true);
            freeaddrinfo(results);
            Socket socket(wrap(s));
            socket.set_no_delay(true);
            return socket;
        }
        close_raw(s);
    }

    freeaddrinfo(results);
    if (error == -1) {
        throw NetError(std::format("timed out connecting to {}:{}", host, port));
    }
    throw_error(std::format("could not connect to {}:{}", host, port), error);
}

#if !defined(_WIN32)
Socket Socket::connect_unix(const std::string& path) {
    const RawSocket s = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) {
        throw_error("could not create unix socket");
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, path.c_str(), sizeof(address.sun_path) - 1);
    if (::connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        const int error = last_error();
        close_raw(s);
        throw_error(std::format("could not connect to {}", path), error);
    }
    return Socket(wrap(s));
}
#endif

void Socket::write_all(std::span<const uint8_t> data) {
    while (!data.empty()) {
#if defined(_WIN32)
        const int sent = ::send(raw(handle_), reinterpret_cast<const char*>(data.data()),
                                static_cast<int>(data.size()), 0);
#else
        const ssize_t sent = ::send(raw(handle_), data.data(), data.size(), MSG_NOSIGNAL);
#endif
        if (sent == kSocketError || sent == 0) {
            throw_error("send failed");
        }
        data = data.subspan(static_cast<size_t>(sent));
    }
}

size_t Socket::read_some(std::span<uint8_t> buffer) {
#if defined(_WIN32)
    const int received =
        ::recv(raw(handle_), reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0);
#else
    const ssize_t received = ::recv(raw(handle_), buffer.data(), buffer.size(), 0);
#endif
    if (received == 0) {
        throw NetError("connection closed by peer");
    }
    if (received == kSocketError) {
        throw_error("receive failed");
    }
    return static_cast<size_t>(received);
}

namespace {

bool wait_for_input(RawSocket s, std::chrono::milliseconds timeout) {
#if defined(_WIN32)
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(s, &readable);
    timeval tv{static_cast<long>(timeout.count() / 1000), static_cast<long>((timeout.count() % 1000) * 1000)};
    const int ready = ::select(0, &readable, nullptr, nullptr, &tv);
#else
    pollfd pfd{s, POLLIN, 0};
    const int ready = ::poll(&pfd, 1, static_cast<int>(timeout.count()));
#endif
    if (ready == kSocketError) {
        throw_error("wait failed");
    }
    return ready > 0;
}

} // namespace

bool Socket::wait_readable(std::chrono::milliseconds timeout) {
    return wait_for_input(raw(handle_), timeout);
}

void Socket::read_exact(std::span<uint8_t> buffer, std::optional<std::chrono::milliseconds> stall_timeout) {
    while (!buffer.empty()) {
        if (stall_timeout && !wait_readable(*stall_timeout)) {
            throw NetError("connection stalled");
        }
        buffer = buffer.subspan(read_some(buffer));
    }
}

void Socket::set_no_delay(bool enabled) {
    const int value = enabled ? 1 : 0;
    setsockopt(raw(handle_), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&value), sizeof(value));
}

bool Socket::peer_is_local() const {
    sockaddr_storage storage{};
    socklen_t length = sizeof(storage);
    if (getpeername(raw(handle_), reinterpret_cast<sockaddr*>(&storage), &length) != 0) {
        return false;
    }
    if (storage.ss_family == AF_INET) {
        return ntohl(reinterpret_cast<const sockaddr_in&>(storage).sin_addr.s_addr) >> 24 == 127;
    }
    if (storage.ss_family != AF_INET6) {
        return false;
    }
    const in6_addr& address = reinterpret_cast<const sockaddr_in6&>(storage).sin6_addr;
    // The dual-stack listener reports 127.0.0.1 as ::ffff:127.0.0.1.
    return IN6_IS_ADDR_LOOPBACK(&address) || (IN6_IS_ADDR_V4MAPPED(&address) && address.s6_addr[12] == 127);
}

void Socket::shutdown() {
    if (valid()) {
#if defined(_WIN32)
        ::shutdown(raw(handle_), SD_BOTH);
#else
        ::shutdown(raw(handle_), SHUT_RDWR);
#endif
    }
}

void Socket::close() {
    if (valid()) {
        close_raw(raw(handle_));
        handle_ = kInvalidSocket;
    }
}

Listener::~Listener() {
    close();
}

Listener::Listener(Listener&& other) noexcept : handle_(other.handle_), port_(other.port_) {
    other.handle_ = kInvalidSocket;
}

Listener& Listener::operator=(Listener&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        port_ = other.port_;
        other.handle_ = kInvalidSocket;
    }
    return *this;
}

Listener Listener::bind_tcp(uint16_t port, BindScope scope) {
    ensure_initialized();

    const bool loopback = scope == BindScope::Loopback;
    // For all interfaces, a dual-stack IPv6 socket accepts both IPv4 and IPv6 clients.
    const RawSocket s = ::socket(loopback ? AF_INET : AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (wrap(s) == kInvalidSocket) {
        throw_error("could not create listening socket");
    }
#if !defined(_WIN32)
    const int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#endif

    sockaddr_storage storage{};
    socklen_t length = 0;
    if (loopback) {
        auto& address = reinterpret_cast<sockaddr_in&>(storage);
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(port);
        length = sizeof(address);
    } else {
        const int off = 0;
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&off), sizeof(off));
        auto& address = reinterpret_cast<sockaddr_in6&>(storage);
        address.sin6_family = AF_INET6;
        address.sin6_addr = in6addr_any;
        address.sin6_port = htons(port);
        length = sizeof(address);
    }

    if (::bind(s, reinterpret_cast<sockaddr*>(&storage), length) != 0 || ::listen(s, 4) != 0) {
        const int error = last_error();
        close_raw(s);
        throw_error(std::format("could not listen on port {}", port), error);
    }
    getsockname(s, reinterpret_cast<sockaddr*>(&storage), &length);

    Listener listener;
    listener.handle_ = wrap(s);
    listener.port_ = ntohs(loopback ? reinterpret_cast<sockaddr_in&>(storage).sin_port
                                    : reinterpret_cast<sockaddr_in6&>(storage).sin6_port);
    return listener;
}

bool Listener::wait_acceptable(std::chrono::milliseconds timeout) {
    return wait_for_input(raw(handle_), timeout);
}

Socket Listener::accept() {
    const RawSocket client = ::accept(raw(handle_), nullptr, nullptr);
    if (wrap(client) == kInvalidSocket) {
        throw_error("accept failed");
    }
    Socket socket(wrap(client));
    socket.set_no_delay(true);
    return socket;
}

void Listener::close() {
    if (handle_ != kInvalidSocket) {
        close_raw(raw(handle_));
        handle_ = kInvalidSocket;
    }
}

} // namespace framebird::net
