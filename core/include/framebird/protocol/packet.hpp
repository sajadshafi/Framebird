#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Packet framing for Framebird wire protocol v1. See docs/protocol.md.
namespace framebird::protocol {

inline constexpr uint32_t kMagic = 0x46425244; // "FBRD"
inline constexpr uint8_t kProtocolVersion = 1;
inline constexpr uint16_t kDefaultPort = 47390;
inline constexpr size_t kHeaderSize = 12;
inline constexpr uint32_t kMaxPayloadSize = 8u * 1024u * 1024u;
inline constexpr std::string_view kBonjourServiceType = "_framebird._tcp";

// A desktop that phones can dial into (Android). It needs a service type of its
// own: older desktops browse the one above and would take a receiver for a phone.
inline constexpr uint16_t kReceiverPort = 47391;
inline constexpr std::string_view kReceiverServiceType = "_framebird-rx._tcp";

enum class MessageType : uint8_t {
    Hello = 1,
    HelloAck = 2,
    StartStream = 3,
    StopStream = 4,
    StreamFormat = 5,
    VideoFrame = 6,
    RequestKeyframe = 7,
    SetCamera = 8,
    SetQuality = 9,
    Ping = 10,
    Pong = 11,
    DeviceStatus = 12,
    Error = 13,
    Bye = 14,
    SetVideoMode = 15,
    SetControl = 16,
    CameraState = 17,
    Attach = 18,
    AttachReply = 19,
    PairReveal = 20,
    PairConfirm = 21,
    PhoneRequest = 22,
};

struct PacketHeader {
    uint8_t type = 0; // raw, so unknown types can be skipped
    uint32_t length = 0;
};

struct Packet {
    uint8_t type = 0;
    std::vector<uint8_t> payload;
};

std::array<uint8_t, kHeaderSize> encode_header(const PacketHeader& header);

// Validates magic, version and size. Throws DecodeError if invalid.
PacketHeader decode_header(std::span<const uint8_t, kHeaderSize> bytes);

} // namespace framebird::protocol
