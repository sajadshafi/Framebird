#pragma once

#include "framebird/net/stream.hpp"
#include "framebird/protocol/messages.hpp"

#include <chrono>
#include <memory>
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
    explicit MessageChannel(std::unique_ptr<net::Stream> stream);

    void send(const Message& message);

    // Waits up to `idle_timeout` for the next message. Returns nullopt if the
    // timeout elapsed with no data. Unknown message types are skipped.
    // Throws net::NetError on disconnect and DecodeError on malformed data.
    std::optional<Message> receive(std::chrono::milliseconds idle_timeout);

    // Refuses larger packets, below the protocol's limit. Reader thread only.
    void set_max_payload(uint32_t bytes) { max_payload_ = bytes; }

    // Unblocks a pending receive from another thread.
    void shutdown() { stream_->shutdown(); }

    // Hands the stream on, e.g. from the attach handshake to a session. The channel
    // reads whole messages only, so nothing is lost. The channel is unusable afterwards.
    std::unique_ptr<net::Stream> release() { return std::move(stream_); }

private:
    std::unique_ptr<net::Stream> stream_;
    std::mutex send_mutex_;
    uint32_t max_payload_ = kMaxPayloadSize;
};

} // namespace framebird::protocol
