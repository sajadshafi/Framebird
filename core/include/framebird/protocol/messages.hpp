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

enum class Orientation : uint8_t { Landscape = 0, Portrait = 1 };

// Manual camera adjustments. Units of the i32 values on the wire:
//   Brightness     phone-defined, 0..100
//   Iso            ISO sensitivity
//   ExposureBias   hundredths of an EV, relative to automatic exposure
//   WhiteBalance   colour temperature in Kelvin
//   Focus          lens position in percent, 0 = nearest, 100 = farthest
//   Zoom           hundredths of the zoom factor (100 = 1×)
//   Light          light level, 0 = off, up to the range's max
//   ExposureTime   shutter time in microseconds
//   Tint           white-balance tint, negative = green, positive = magenta
//   Mirror, Flip   1 = mirror left-right / flip upside down, 0 = as captured
enum class CameraControl : uint8_t {
    Brightness = 0,
    Iso = 1,
    ExposureBias = 2,
    WhiteBalance = 3,
    Focus = 4,
    Zoom = 5,
    Light = 6,
    ExposureTime = 7,
    Tint = 8,
    Mirror = 9,
    Flip = 10,
};

enum class ErrorCode : uint16_t {
    Unknown = 0,
    UnsupportedVersion = 1,
    CameraUnavailable = 2,
    PermissionDenied = 3,
    Busy = 4,
    ThermalLimit = 5,
    NeedsConfirmation = 6, // the phone's user hasn't allowed the camera to start yet
};

struct Hello {
    uint16_t protocol_version = kProtocolVersion;
    std::string client_name;
    std::string client_id;
};

// A capture size one camera can deliver, and its highest frame rate there.
// Sizes are landscape; portrait output swaps them.
struct ModeCapability {
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t max_fps = 0;

    bool operator==(const ModeCapability&) const = default;
};

struct ControlRange {
    static constexpr uint8_t kHasAuto = 0x01;     // can be left to the camera
    static constexpr uint8_t kOpticalZoom = 0x02; // Zoom only: part of the range switches lenses
    static constexpr uint8_t kLogScale = 0x04;    // steps are ratios, not differences (exposure time)

    CameraControl control = CameraControl::Brightness;
    uint8_t flags = 0;
    int32_t min = 0;
    int32_t max = 0;
    int32_t step = 1;
    int32_t default_value = 0;

    [[nodiscard]] bool has_auto() const { return (flags & kHasAuto) != 0; }
    bool operator==(const ControlRange&) const = default;
};

// What one camera offers. A control the camera can't adjust is left out.
struct CameraCapabilities {
    CameraPosition camera = CameraPosition::Back;
    std::vector<ModeCapability> modes;
    std::vector<ControlRange> controls;

    [[nodiscard]] const ControlRange* control(CameraControl id) const;
    bool operator==(const CameraCapabilities&) const = default;
};

struct HelloAck {
    uint16_t protocol_version = kProtocolVersion;
    std::string device_name;
    std::string device_model;
    std::vector<CameraPosition> cameras;
    std::vector<QualityPreset> presets;
    // Appended after `presets`; empty from phones that predate it, which only understand presets.
    std::vector<CameraCapabilities> capabilities;
    // Appended after `capabilities`: the phone app's version, e.g. "0.1.0 (build 42, 1a2b3c4)".
    // Empty from phones that predate it.
    std::string app_version;

    [[nodiscard]] const CameraCapabilities* capabilities_for(CameraPosition camera) const;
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

// The capture mode to use, replacing `quality`. Width and height are landscape
// and the phone rotates them for portrait. `adaptive` lets the phone step down
// under heat because part of the choice was Auto.
struct SetVideoMode {
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t fps = 0;
    Orientation orientation = Orientation::Landscape;
    bool adaptive = true;

    bool operator==(const SetVideoMode&) const = default;
};

struct ControlValue {
    CameraControl control = CameraControl::Brightness;
    bool automatic = true; // the camera decides; `value` is ignored when setting
    int32_t value = 0;

    bool operator==(const ControlValue&) const = default;
};

// Applies to `camera` whenever it's active, so each camera keeps its own adjustments.
// A phone that dialled in sends it too, when the adjustment was made on the phone.
struct SetControl {
    CameraPosition camera = CameraPosition::Back;
    ControlValue setting;
};

// The active camera's current adjustments, sent after it starts and after every
// SetControl. Automatic controls report the value the camera chose at that moment.
struct CameraState {
    CameraPosition camera = CameraPosition::Back;
    std::vector<ControlValue> controls;

    [[nodiscard]] const ControlValue* control(CameraControl id) const;
};

// ---- Phones that dial in to the desktop (docs/protocol.md, "Receiver connections") ----

inline constexpr size_t kPairingHashSize = 32;

// First message on a receiver connection. With `pair`, asks for first-time
// pairing and commits to the nonce it reveals later.
struct Attach {
    uint16_t protocol_version = kProtocolVersion;
    std::string platform; // "android"
    std::string device_name;
    std::string device_model;
    std::string app_version;
    bool pair = false;
    std::vector<uint8_t> commitment; // kPairingHashSize bytes when pairing, else empty
};

enum class AttachStatus : uint8_t {
    Accepted = 0,           // the session follows, starting with the desktop's Hello
    Pairing = 1,            // carries the desktop's nonce; the phone answers with PairReveal
    NotPaired = 2,          // this desktop doesn't know the phone; pair first
    Busy = 3,               // streaming from another phone, or pairing with one
    UnsupportedVersion = 4,
    Declined = 5,           // refused on the computer, timed out or failed verification
};

struct AttachReply {
    AttachStatus status = AttachStatus::Accepted;
    std::string computer_name;
    std::vector<uint8_t> nonce; // kPairingHashSize bytes for Pairing, else empty
};

struct PairReveal {
    std::vector<uint8_t> nonce;
};

// Whether the phone's user saw the same code on both screens.
struct PairConfirm {
    bool matches = false;
};

// What the user changed on the phone. The desktop owns the session, so it applies
// the request and answers with the usual StartStream, SetCamera or SetVideoMode.
struct PhoneRequest {
    std::optional<bool> streaming;
    std::optional<CameraPosition> camera;

    // Resolution and frame rate, 0 meaning Auto, as chosen on the phone.
    struct Video {
        uint16_t height = 0;
        uint16_t fps = 0;
        Orientation orientation = Orientation::Landscape;
        bool operator==(const Video&) const = default;
    };
    std::optional<Video> video;
};

using Message = std::variant<Hello, HelloAck, StartStream, StopStream, StreamFormat, VideoFrame, RequestKeyframe,
                             SetCamera, SetQuality, Ping, Pong, DeviceStatus, Error, Bye, SetVideoMode, SetControl,
                             CameraState, Attach, AttachReply, PairReveal, PairConfirm, PhoneRequest>;

MessageType type_of(const Message& message);

Packet encode(const Message& message);

// Decodes a packet. Returns nullopt for unknown message types, which callers
// skip for forward compatibility. Throws DecodeError for malformed payloads.
std::optional<Message> decode(const Packet& packet);

std::string_view to_string(MessageType type);
std::string_view to_string(CameraPosition camera);
std::string_view to_string(CameraControl control);
// `phone` is what to call it in the sentence: "iPhone" or "phone".
std::string to_string(ErrorCode code, std::string_view phone = "iPhone");

} // namespace framebird::protocol
