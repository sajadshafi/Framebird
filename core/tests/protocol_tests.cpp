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
    CHECK(quality_label(QualityPreset::Auto) == "Auto");
}
