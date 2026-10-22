#include "framebird/protocol/messages.hpp"

#include "framebird/util/byte_io.hpp"

#include <format>

namespace framebird::protocol {
namespace {

constexpr uint8_t kKeyframeFlag = 0x01;

template <typename... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

template <typename Enum>
Enum read_enum(ByteReader& reader, Enum max_value) {
    const uint8_t raw = reader.u8();
    if (raw > static_cast<uint8_t>(max_value)) {
        throw DecodeError(std::format("enum value {} out of range", raw));
    }
    return static_cast<Enum>(raw);
}

CameraPosition read_camera(ByteReader& reader) {
    return read_enum(reader, CameraPosition::Front);
}

QualityPreset read_quality(ByteReader& reader) {
    return read_enum(reader, QualityPreset::HD1080p60);
}

template <typename Enum>
void write_enum_list(ByteWriter& writer, const std::vector<Enum>& values) {
    writer.u8(static_cast<uint8_t>(values.size()));
    for (const Enum value : values) {
        writer.u8(static_cast<uint8_t>(value));
    }
}

template <typename Enum, typename ReadOne>
std::vector<Enum> read_enum_list(ByteReader& reader, ReadOne read_one) {
    std::vector<Enum> values(reader.u8());
    for (auto& value : values) {
        value = read_one(reader);
    }
    return values;
}

void write_payload(ByteWriter& w, const Message& message) {
    std::visit(Overloaded{
                   [&](const Hello& m) {
                       w.u16(m.protocol_version);
                       w.string(m.client_name);
                       w.string(m.client_id);
                   },
                   [&](const HelloAck& m) {
                       w.u16(m.protocol_version);
                       w.string(m.device_name);
                       w.string(m.device_model);
                       write_enum_list(w, m.cameras);
                       write_enum_list(w, m.presets);
                   },
                   [&](const StartStream& m) {
                       w.u8(static_cast<uint8_t>(m.camera));
                       w.u8(static_cast<uint8_t>(m.quality));
                   },
                   [&](const StreamFormat& m) {
                       w.u8(static_cast<uint8_t>(m.codec));
                       w.u16(m.width);
                       w.u16(m.height);
                       w.u16(m.fps);
                       w.blob(m.sps);
                       w.blob(m.pps);
                   },
                   [&](const VideoFrame& m) {
                       w.u64(m.pts_us);
                       w.u8(m.keyframe ? kKeyframeFlag : 0);
                       w.bytes(m.data);
                   },
                   [&](const SetCamera& m) { w.u8(static_cast<uint8_t>(m.camera)); },
                   [&](const SetQuality& m) { w.u8(static_cast<uint8_t>(m.quality)); },
                   [&](const Ping& m) {
                       w.u64(m.nonce);
                       w.u64(m.sent_us);
                   },
                   [&](const Pong& m) {
                       w.u64(m.nonce);
                       w.u64(m.sent_us);
                   },
                   [&](const DeviceStatus& m) {
                       w.u8(m.battery_percent);
                       w.boolean(m.charging);
                       w.u8(static_cast<uint8_t>(m.thermal));
                   },
                   [&](const Error& m) {
                       w.u16(static_cast<uint16_t>(m.code));
                       w.string(m.message);
                   },
                   [&](const Bye& m) { w.string(m.reason); },
                   [](const StopStream&) {},
                   [](const RequestKeyframe&) {},
               },
               message);
}

Message read_payload(MessageType type, ByteReader& r) {
    switch (type) {
    case MessageType::Hello: {
        Hello m;
        m.protocol_version = r.u16();
        m.client_name = r.string();
        m.client_id = r.string();
        return m;
    }
    case MessageType::HelloAck: {
        HelloAck m;
        m.protocol_version = r.u16();
        m.device_name = r.string();
        m.device_model = r.string();
        m.cameras = read_enum_list<CameraPosition>(r, read_camera);
        m.presets = read_enum_list<QualityPreset>(r, read_quality);
        return m;
    }
    case MessageType::StartStream: {
        StartStream m;
        m.camera = read_camera(r);
        m.quality = read_quality(r);
        return m;
    }
    case MessageType::StopStream:
        return StopStream{};
    case MessageType::StreamFormat: {
        StreamFormat m;
        m.codec = read_enum(r, VideoCodec::H264);
        m.width = r.u16();
        m.height = r.u16();
        m.fps = r.u16();
        m.sps = r.blob();
        m.pps = r.blob();
        return m;
    }
    case MessageType::VideoFrame: {
        VideoFrame m;
        m.pts_us = r.u64();
        m.keyframe = (r.u8() & kKeyframeFlag) != 0;
        const auto data = r.rest();
        m.data.assign(data.begin(), data.end());
        return m;
    }
    case MessageType::RequestKeyframe:
        return RequestKeyframe{};
    case MessageType::SetCamera:
        return SetCamera{read_camera(r)};
    case MessageType::SetQuality:
        return SetQuality{read_quality(r)};
    case MessageType::Ping: {
        Ping m;
        m.nonce = r.u64();
        m.sent_us = r.u64();
        return m;
    }
    case MessageType::Pong: {
        Pong m;
        m.nonce = r.u64();
        m.sent_us = r.u64();
        return m;
    }
    case MessageType::DeviceStatus: {
        DeviceStatus m;
        m.battery_percent = r.u8();
        m.charging = r.boolean();
        m.thermal = read_enum(r, ThermalState::Critical);
        return m;
    }
    case MessageType::Error: {
        Error m;
        m.code = static_cast<ErrorCode>(r.u16());
        m.message = r.string();
        return m;
    }
    case MessageType::Bye:
        return Bye{r.string()};
    }
    throw DecodeError("unhandled message type");
}

bool is_known_type(uint8_t raw) {
    return raw >= static_cast<uint8_t>(MessageType::Hello) && raw <= static_cast<uint8_t>(MessageType::Bye);
}

} // namespace

MessageType type_of(const Message& message) {
    // Variant alternatives are declared in MessageType order, starting at 1.
    return static_cast<MessageType>(message.index() + 1);
}

Packet encode(const Message& message) {
    ByteWriter writer;
    write_payload(writer, message);
    return {static_cast<uint8_t>(type_of(message)), writer.take()};
}

std::optional<Message> decode(const Packet& packet) {
    if (!is_known_type(packet.type)) {
        return std::nullopt;
    }
    ByteReader reader(packet.payload);
    return read_payload(static_cast<MessageType>(packet.type), reader);
}

std::string_view to_string(MessageType type) {
    switch (type) {
    case MessageType::Hello: return "Hello";
    case MessageType::HelloAck: return "HelloAck";
    case MessageType::StartStream: return "StartStream";
    case MessageType::StopStream: return "StopStream";
    case MessageType::StreamFormat: return "StreamFormat";
    case MessageType::VideoFrame: return "VideoFrame";
    case MessageType::RequestKeyframe: return "RequestKeyframe";
    case MessageType::SetCamera: return "SetCamera";
    case MessageType::SetQuality: return "SetQuality";
    case MessageType::Ping: return "Ping";
    case MessageType::Pong: return "Pong";
    case MessageType::DeviceStatus: return "DeviceStatus";
    case MessageType::Error: return "Error";
    case MessageType::Bye: return "Bye";
    }
    return "Unknown";
}

std::string_view to_string(CameraPosition camera) {
    return camera == CameraPosition::Front ? "Front camera" : "Rear camera";
}

std::string_view to_string(ErrorCode code) {
    switch (code) {
    case ErrorCode::UnsupportedVersion: return "This iPhone app needs an update to work with this computer.";
    case ErrorCode::CameraUnavailable: return "The iPhone camera is in use by another app.";
    case ErrorCode::PermissionDenied: return "Allow camera access for Framebird in iPhone Settings.";
    case ErrorCode::Busy: return "This iPhone is already streaming to another computer.";
    case ErrorCode::ThermalLimit: return "The iPhone is too warm. Quality was reduced to let it cool down.";
    case ErrorCode::Unknown: break;
    }
    return "Something went wrong on the iPhone.";
}

} // namespace framebird::protocol
