#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>

namespace framebird::net {

// Raised for connection failures, resets and unexpected closes.
class NetError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Platform socket handle, widened so the header stays free of OS includes.
using NativeSocket = std::intptr_t;
inline constexpr NativeSocket kInvalidSocket = -1;

// A connected, blocking stream socket. Move-only; closes on destruction.
//
// One thread may read while another writes. `shutdown()` is safe to call from
// any thread and unblocks a pending read.
class Socket {
public:
    Socket() = default;
    explicit Socket(NativeSocket handle) : handle_(handle) {}
    ~Socket();

    Socket(Socket&& other) noexcept;
    Socket& operator=(Socket&& other) noexcept;
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // Connects to `host:port` (name or IPv4/IPv6 literal) within `timeout`.
    static Socket connect_tcp(const std::string& host, uint16_t port, std::chrono::milliseconds timeout);

#if !defined(_WIN32)
    // Connects to a Unix-domain stream socket, e.g. /var/run/usbmuxd.
    static Socket connect_unix(const std::string& path);
#endif

    void write_all(std::span<const uint8_t> data);

    // Returns true once data (or a close) is ready to read, false on timeout.
    [[nodiscard]] bool wait_readable(std::chrono::milliseconds timeout);

    // Blocks until at least one byte arrives. Throws NetError on close or error.
    size_t read_some(std::span<uint8_t> buffer);

    // Fills `buffer` completely. Throws NetError if the peer closes first, or if
    // `stall_timeout` is set and passes without any progress.
    void read_exact(std::span<uint8_t> buffer,
                    std::optional<std::chrono::milliseconds> stall_timeout = std::nullopt);

    void set_no_delay(bool enabled);

    // Whether the other end is on this computer, which is how phones on a USB cable arrive.
    [[nodiscard]] bool peer_is_local() const;

    void shutdown();
    void close();

    [[nodiscard]] bool valid() const { return handle_ != kInvalidSocket; }
    [[nodiscard]] NativeSocket native() const { return handle_; }

private:
    NativeSocket handle_ = kInvalidSocket;
};

enum class BindScope {
    AllInterfaces, // reachable from the network (IPv4 and IPv6)
    Loopback,      // 127.0.0.1 only, e.g. for tests
};

// A listening TCP socket.
class Listener {
public:
    Listener() = default;
    ~Listener();

    Listener(Listener&& other) noexcept;
    Listener& operator=(Listener&& other) noexcept;
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    static Listener bind_tcp(uint16_t port, BindScope scope = BindScope::AllInterfaces);

    // Returns true once accept() won't block, false on timeout.
    [[nodiscard]] bool wait_acceptable(std::chrono::milliseconds timeout);

    // Blocks until a client connects. Throws NetError once the listener is closed.
    Socket accept();
    void close();

    [[nodiscard]] uint16_t port() const { return port_; }

private:
    NativeSocket handle_ = kInvalidSocket;
    uint16_t port_ = 0;
};

} // namespace framebird::net
