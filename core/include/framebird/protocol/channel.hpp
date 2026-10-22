#pragma once

#include "framebird/net/socket.hpp"
#include "framebird/protocol/messages.hpp"

#include <chrono>
#include <mutex>
#include <optional>

namespace framebird::protocol {

// Sends and receives whole protocol messages over a connected socket.
//
// `send` may be called from any thread. `receive` must only be called from a
// single reader thread.
class MessageChannel {
public:
    explicit MessageChannel(net::Socket socket);

    void send(const Message& message);

    // Waits up to `idle_timeout` for the next message. Returns nullopt if the
    // timeout elapsed with no data. Unknown message types are skipped.
    // Throws net::NetError on disconnect and DecodeError on malformed data.
    std::optional<Message> receive(std::chrono::milliseconds idle_timeout);

    // Unblocks a pending receive from another thread.
    void shutdown() { socket_.shutdown(); }

private:
    net::Socket socket_;
    std::mutex send_mutex_;
};

} // namespace framebird::protocol
