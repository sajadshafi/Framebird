#include "test.hpp"

#include "framebird/protocol/messages.hpp"
#include "framebird/session/quality.hpp"
#include "framebird/util/byte_io.hpp"

using namespace framebird;
using namespace framebird::protocol;

namespace {

template <typename T>
T round_trip(const T& message) {
    const Packet packet = encode(message);
    const auto decoded = decode(packet);
    CHECK(decoded.has_value());
    CHECK(std::holds_alternative<T>(*decoded));
    return std::get<T>(*decoded);
}

} // namespace

TEST_CASE("protocol: header encodes magic, version and length") {
    const auto bytes = encode_header({static_cast<uint8_t>(MessageType::Ping), 16});
    CHECK(bytes[0] == 'F' && bytes[1] == 'B' && bytes[2] == 'R' && bytes[3] == 'D');
    CHECK(bytes[4] == kProtocolVersion);

    const PacketHeader header = decode_header(bytes);
    CHECK(header.type == static_cast<uint8_t>(MessageType::Ping));
    CHECK(header.length == 16);
}

TEST_CASE("protocol: header rejects bad magic and oversize payloads") {
    auto bytes = encode_header({1, 0});
    bytes[0] = 'X';
    CHECK_THROWS(decode_header(bytes));

    CHECK_THROWS(decode_header(encode_header({1, kMaxPayloadSize + 1})));
}

TEST_CASE("protocol: message type follows variant order") {
    CHECK(type_of(Hello{}) == MessageType::Hello);
    CHECK(type_of(VideoFrame{}) == MessageType::VideoFrame);
    CHECK(type_of(Bye{}) == MessageType::Bye);
}

TEST_CASE("protocol: HelloAck round-trips lists and strings") {
    HelloAck ack;
    ack.device_name = "Test iPhone";
    ack.device_model = "iPhone15,2";
    ack.cameras = {CameraPosition::Back, CameraPosition::Front};
    ack.presets = {QualityPreset::Auto, QualityPreset::HD1080p60};

    const HelloAck out = round_trip(ack);
    CHECK(out.device_name == ack.device_name);
    CHECK(out.device_model == ack.device_model);
    CHECK(out.cameras == ack.cameras);
    CHECK(out.presets == ack.presets);
}

TEST_CASE("protocol: StreamFormat and VideoFrame round-trip") {
    StreamFormat format{VideoCodec::H264, 1920, 1080, 30, {0x67, 0x42}, {0x68, 0xCE}};
    const StreamFormat f = round_trip(format);
    CHECK(f.width == 1920 && f.height == 1080 && f.fps == 30);
    CHECK(f.sps == format.sps && f.pps == format.pps);

    VideoFrame frame{123456789, true, {0, 0, 0, 2, 0x65, 0x88}};
    const VideoFrame v = round_trip(frame);
    CHECK(v.pts_us == frame.pts_us);
    CHECK(v.keyframe);
    CHECK(v.data == frame.data);
}

TEST_CASE("protocol: control messages round-trip") {
    CHECK(round_trip(StartStream{CameraPosition::Front, QualityPreset::HD720p30}).camera == CameraPosition::Front);
    CHECK(round_trip(SetQuality{QualityPreset::HD1080p30}).quality == QualityPreset::HD1080p30);
    CHECK(round_trip(Ping{7, 99}).nonce == 7);
    CHECK(round_trip(DeviceStatus{80, true, ThermalState::Fair}).thermal == ThermalState::Fair);
    CHECK(round_trip(Error{ErrorCode::Busy, "busy"}).code == ErrorCode::Busy);
    CHECK(round_trip(Bye{"later"}).reason == "later");
}

TEST_CASE("protocol: unknown types are skipped, bad enums are rejected") {
    CHECK(!decode(Packet{200, {}}).has_value());
    CHECK_THROWS(decode(Packet{static_cast<uint8_t>(MessageType::SetCamera), {9}}));
}

TEST_CASE("quality: auto resolves per transport") {
    CHECK(video_mode_for(QualityPreset::Auto, Transport::Usb).height == 1080);
    CHECK(video_mode_for(QualityPreset::Auto, Transport::WiFi).height == 720);
    CHECK(video_mode_for(QualityPreset::HD1080p60, Transport::WiFi).fps == 60);
}

TEST_CASE("protocol: HelloAck carries camera capabilities after the presets") {
    HelloAck ack;
    ack.cameras = {CameraPosition::Back};
    ack.capabilities = {{CameraPosition::Back,
                         {{1920, 1080, 60}, {3840, 2160, 30}},
                         {{CameraControl::Iso, ControlRange::kHasAuto, 25, 3000, 1, 100},
                          {CameraControl::ExposureBias, 0, -800, 800, 10, 0}}}};

    ack.app_version = "0.1.0 (build 42, 1a2b3c4)";

    const HelloAck out = round_trip(ack);
    CHECK(out.capabilities == ack.capabilities);
    CHECK(out.app_version == ack.app_version);
    CHECK(out.capabilities_for(CameraPosition::Back)->control(CameraControl::Iso)->has_auto());
    CHECK(out.capabilities_for(CameraPosition::Front) == nullptr);
    CHECK(out.capabilities[0].control(CameraControl::ExposureBias)->min == -800);
}

TEST_CASE("protocol: HelloAck from an older phone has no capabilities") {
    HelloAck ack;
    ack.device_name = "Old iPhone";
    ack.presets = {QualityPreset::Auto};
    Packet packet = encode(ack);
    // An older phone ends after the presets: drop the empty capability list (1 byte) and the
    // empty version string (2 bytes).
    packet.payload.resize(packet.payload.size() - 3);
    const HelloAck out = std::get<HelloAck>(*decode(packet));
    CHECK(out.device_name == "Old iPhone");
    CHECK(out.capabilities.empty());
    CHECK(out.app_version.empty());
}

TEST_CASE("protocol: video mode, controls and camera state round-trip") {
    const SetVideoMode mode = round_trip(SetVideoMode{1920, 1080, 30, Orientation::Portrait, false});
    CHECK(mode == (SetVideoMode{1920, 1080, 30, Orientation::Portrait, false}));

    const SetControl control =
        round_trip(SetControl{CameraPosition::Front, {CameraControl::ExposureBias, false, -70}});
    CHECK(control.camera == CameraPosition::Front);
    CHECK(control.setting == (ControlValue{CameraControl::ExposureBias, false, -70}));

    const CameraState state = round_trip(CameraState{
        CameraPosition::Back, {{CameraControl::WhiteBalance, true, 4300}, {CameraControl::Light, false, 2}}});
    CHECK(state.controls.size() == 2);
    CHECK(state.control(CameraControl::WhiteBalance)->value == 4300);
    CHECK(state.control(CameraControl::Light)->value == 2);
    CHECK(state.control(CameraControl::Zoom) == nullptr);

    const CameraState flipped = round_trip(CameraState{
        CameraPosition::Front, {{CameraControl::ExposureTime, false, 16667}, {CameraControl::Flip, false, 1}}});
    CHECK(flipped.control(CameraControl::ExposureTime)->value == 16667);
    CHECK(flipped.control(CameraControl::Flip)->value == 1);
}

namespace {

CameraCapabilities iphone_rear() {
    return {CameraPosition::Back, {{1280, 720, 60}, {1920, 1080, 60}, {2560, 1440, 60}, {3840, 2160, 60}}, {}};
}

const std::vector<ModeLimit> kOutput{{720, 60}, {1080, 60}, {1440, 60}, {2160, 30}};

} // namespace

TEST_CASE("video path: resolution and frame rate are chosen independently") {
    const VideoPath usb(iphone_rear(), Transport::Usb, kOutput);
    const ResolvedVideo resolved = usb.resolve({1080, 30});
    CHECK(resolved.fallback.empty());
    CHECK(resolved.mode == (SetVideoMode{1920, 1080, 30, Orientation::Landscape, false}));

    CHECK(usb.resolve({1080, 60}).mode.fps == 60);
    CHECK(usb.resolve({720, 24}).mode.fps == 24);
    CHECK(usb.resolve({2160, 30}).mode.width == 3840);
    CHECK(usb.resolve({1440, 60}).mode == (SetVideoMode{2560, 1440, 60, Orientation::Landscape, false}));
}

TEST_CASE("video path: auto favours a stable mode per transport") {
    const VideoPath usb(iphone_rear(), Transport::Usb, kOutput);
    const VideoPath wifi(iphone_rear(), Transport::WiFi, kOutput);
    CHECK(usb.resolve({}).mode == (SetVideoMode{1920, 1080, 30, Orientation::Landscape, true}));
    CHECK(wifi.resolve({}).mode.height == 720);
    CHECK(wifi.resolve({0, 60}).mode.height == 720);
    CHECK(wifi.resolve({0, 60}).mode.fps == 60);
    // Fixed resolution with Auto frame rate stays at 30.
    CHECK(usb.resolve({2160, 0}).mode.fps == 30);
}

TEST_CASE("video path: each limit explains itself") {
    const VideoPath usb(iphone_rear(), Transport::Usb, kOutput);
    const VideoPath wifi(iphone_rear(), Transport::WiFi, kOutput);

    CHECK(usb.check(2160, 30).ok());
    CHECK(usb.check(2160, 60).limiter == Limiter::Output); // the phone could, the output can't
    CHECK(usb.max_fps(2160) == 30);
    // Wi-Fi offers the same modes as USB.
    CHECK(wifi.check(2160, 30).ok());
    CHECK(wifi.check(1080, 60).ok());
    CHECK(wifi.check(1440, 60).ok());

    const VideoPath front({CameraPosition::Front, {{1920, 1080, 30}}, {}}, Transport::Usb, kOutput);
    CHECK(front.check(1080, 60).limiter == Limiter::Phone);
    CHECK(front.check(2160).limiter == Limiter::Phone);
}

TEST_CASE("video path: unavailable choices fall back with a reason") {
    const VideoPath front({CameraPosition::Front, {{1280, 720, 60}, {1920, 1080, 30}}, {}}, Transport::WiFi, kOutput);
    const ResolvedVideo resolved = front.resolve({2160, 30});
    CHECK(resolved.mode.height == 720);
    CHECK(resolved.fallback == "This camera can't capture 4K");

    const ResolvedVideo too_fast = front.resolve({1080, 60});
    CHECK(too_fast.mode.height == 1080);
    CHECK(too_fast.mode.fps == 30);
    CHECK(too_fast.fallback == "This camera tops out at 30 fps at 1080p");
}

TEST_CASE("video path: phones without capabilities use their presets") {
    HelloAck old;
    old.presets = {QualityPreset::Auto, QualityPreset::HD720p30, QualityPreset::HD1080p30};
    const VideoPath path = video_path(old, CameraPosition::Back, Transport::Usb, kOutput);
    CHECK(path.max_fps(1080) == 30);
    CHECK(path.max_fps(2160) == 0);
    // The limit is the old app, not the camera: say how to get more.
    CHECK(path.check(2160).reason == "Update Framebird on the iPhone for 4K");
    CHECK(path.check(1080, 60).reason == "Update Framebird on the iPhone for 60 fps at 1080p");
    CHECK(preset_for(path.resolve({1080, 30}).mode) == QualityPreset::HD1080p30);
    CHECK(preset_for(SetVideoMode{1920, 1080, 60}) == QualityPreset::HD1080p60);
    CHECK(resolution_label(2160) == "4K");
    CHECK(resolution_label(1440) == "1440p");
    CHECK(resolution_name(1440) == "QHD");
    CHECK(frame_rate_label(0) == "Auto");
}
