#pragma once

#include "framebird/net/socket.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace framebird::net {

// A connected, blocking byte stream: a plain socket, or an encrypted one.
//
// One thread may read while another writes. `shutdown()` is safe to call from
// any thread and unblocks a pending read. Failures throw NetError.
class Stream {
public:
    virtual ~Stream() = default;

    virtual void write_all(std::span<const uint8_t> data) = 0;
    // Returns true once data (or a close) is ready to read, false on timeout.
    [[nodiscard]] virtual bool wait_readable(std::chrono::milliseconds timeout) = 0;
    // Fills `buffer` completely, or throws if the peer closes or stalls for `stall_timeout`.
    virtual void read_exact(std::span<uint8_t> buffer, std::optional<std::chrono::milliseconds> stall_timeout) = 0;
    virtual void shutdown() = 0;
};

// An unencrypted TCP stream: the iPhone link over USB or Wi-Fi.
class SocketStream final : public Stream {
public:
    explicit SocketStream(Socket socket) : socket_(std::move(socket)) {}

    void write_all(std::span<const uint8_t> data) override { socket_.write_all(data); }
    bool wait_readable(std::chrono::milliseconds timeout) override { return socket_.wait_readable(timeout); }
    void read_exact(std::span<uint8_t> buffer, std::optional<std::chrono::milliseconds> stall_timeout) override {
        socket_.read_exact(buffer, stall_timeout);
    }
    void shutdown() override { socket_.shutdown(); }

private:
    Socket socket_;
};

} // namespace framebird::net
