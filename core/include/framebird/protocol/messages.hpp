#pragma once

#include "framebird/protocol/packet.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace framebird::protocol {

enum class CameraPosition : uint8_t { Back = 0, Front = 1 };

enum class QualityPreset : uint8_t { Auto = 0, HD720p30 = 1, HD1080p30 = 2, HD1080p60 = 3 };

enum class VideoCodec : uint8_t { H264 = 1 };

enum class ThermalState : uint8_t { Nominal = 0, Fair = 1, Serious = 2, Critical = 3 };

enum class ErrorCode : uint16_t {
    Unknown = 0,
    UnsupportedVersion = 1,
    CameraUnavailable = 2,
    PermissionDenied = 3,
    Busy = 4,
    ThermalLimit = 5,
};

struct Hello {
    uint16_t protocol_version = kProtocolVersion;
    std::string client_name;
    std::string client_id;
};

struct HelloAck {
    uint16_t protocol_version = kProtocolVersion;
    std::string device_name;
    std::string device_model;
    std::vector<CameraPosition> cameras;
    std::vector<QualityPreset> presets;
};

struct StartStream {
    CameraPosition camera = CameraPosition::Back;
    QualityPreset quality = QualityPreset::Auto;
};

struct StopStream {};

struct StreamFormat {
    VideoCodec codec = VideoCodec::H264;
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t fps = 0;
    std::vector<uint8_t> sps;
    std::vector<uint8_t> pps;
};

// One H.264 access unit in AVCC form (each NAL prefixed by a 4-byte length).
struct VideoFrame {
    uint64_t pts_us = 0;
    bool keyframe = false;
    std::vector<uint8_t> data;
};

struct RequestKeyframe {};

struct SetCamera {
    CameraPosition camera = CameraPosition::Back;
};

struct SetQuality {
    QualityPreset quality = QualityPreset::Auto;
};

struct Ping {
    uint64_t nonce = 0;
    uint64_t sent_us = 0;
};

struct Pong {
    uint64_t nonce = 0;
    uint64_t sent_us = 0;
};

struct DeviceStatus {
    static constexpr uint8_t kBatteryUnknown = 255;
    uint8_t battery_percent = kBatteryUnknown;
    bool charging = false;
    ThermalState thermal = ThermalState::Nominal;
};

struct Error {
    ErrorCode code = ErrorCode::Unknown;
    std::string message;
};

struct Bye {
    std::string reason;
};

using Message = std::variant<Hello, HelloAck, StartStream, StopStream, StreamFormat, VideoFrame,
                             RequestKeyframe, SetCamera, SetQuality, Ping, Pong, DeviceStatus, Error, Bye>;

MessageType type_of(const Message& message);

Packet encode(const Message& message);

// Decodes a packet. Returns nullopt for unknown message types, which callers
// skip for forward compatibility. Throws DecodeError for malformed payloads.
std::optional<Message> decode(const Packet& packet);

std::string_view to_string(MessageType type);
std::string_view to_string(CameraPosition camera);
std::string_view to_string(ErrorCode code);

} // namespace framebird::protocol
