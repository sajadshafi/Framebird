#include "framebird/protocol/channel.hpp"

#include <array>

namespace framebird::protocol {
namespace {

// Once a packet has started, the rest of it must arrive within this window.
constexpr std::chrono::milliseconds kStallTimeout{5000};

} // namespace

MessageChannel::MessageChannel(net::Socket socket) : socket_(std::move(socket)) {}

void MessageChannel::send(const Message& message) {
    const Packet packet = encode(message);
    const auto header = encode_header({packet.type, static_cast<uint32_t>(packet.payload.size())});

    std::scoped_lock lock(send_mutex_);
    socket_.write_all(header);
    if (!packet.payload.empty()) {
        socket_.write_all(packet.payload);
    }
}

std::optional<Message> MessageChannel::receive(std::chrono::milliseconds idle_timeout) {
    for (;;) {
        // Idle time between packets is normal; a stall inside a packet is a broken link.
        if (!socket_.wait_readable(idle_timeout)) {
            return std::nullopt;
        }

        std::array<uint8_t, kHeaderSize> header_bytes{};
        socket_.read_exact(header_bytes, kStallTimeout);

        const PacketHeader header = decode_header(header_bytes);
        Packet packet{header.type, std::vector<uint8_t>(header.length)};
        socket_.read_exact(packet.payload, kStallTimeout);

        if (auto message = decode(packet)) {
            return message;
        }
    }
}

} // namespace framebird::protocol
