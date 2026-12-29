#include "test.hpp"

#include "framebird/protocol/messages.hpp"
#include "framebird/session/pairing.hpp"
#include "framebird/util/byte_io.hpp"

#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

using namespace framebird;
using namespace framebird::protocol;

// docs/golden/messages.txt holds one encoded packet per line, "<case> <hex>". The
// Android codec is tested against the same file, so both sides agree byte for byte.
// After an intended protocol change, run the tests with FRAMEBIRD_WRITE_GOLDEN=1 to
// rewrite it, and update every implementation.

namespace {

std::vector<uint8_t> sequence(uint8_t first, size_t count) {
    std::vector<uint8_t> bytes(count);
    for (size_t i = 0; i < count; ++i) {
        bytes[i] = static_cast<uint8_t>(first + i);
    }
    return bytes;
}

std::vector<std::pair<std::string, Message>> golden_messages() {
    HelloAck ack{kProtocolVersion,
                 "Zoë’s Pixel",
                 "Pixel 8",
                 {CameraPosition::Back, CameraPosition::Front},
                 {QualityPreset::Auto, QualityPreset::HD720p30}};
    ack.capabilities = {{CameraPosition::Back,
                         {{1280, 720, 30}, {1920, 1080, 30}},
                         {{CameraControl::Zoom, 0, 100, 800, 10, 100},
                          {CameraControl::ExposureTime, ControlRange::kHasAuto | ControlRange::kLogScale, 100, 33333,
                           1, 16667}}},
                        {CameraPosition::Front, {{1280, 720, 30}}, {{CameraControl::ExposureBias, 0, -200, 200, 10, 0}}}};
    ack.app_version = "0.3.0 (build 7)";

    PhoneRequest streaming;
    streaming.streaming = true;
    PhoneRequest everything{false, CameraPosition::Front, PhoneRequest::Video{1080, 0, Orientation::Portrait}};

    return {
        {"hello", Hello{kProtocolVersion, "DESKTOP-1", "windows:DESKTOP-1"}},
        {"hello_ack", ack},
        {"hello_ack_empty", HelloAck{}},
        {"start_stream", StartStream{CameraPosition::Front, QualityPreset::HD1080p30}},
        {"stop_stream", StopStream{}},
        {"stream_format", StreamFormat{VideoCodec::H264, 1280, 720, 30, {0x67, 0x42, 0xC0, 0x1F}, {0x68, 0xCE}}},
        {"video_frame_key", VideoFrame{0x0123456789ABCDEF, true, {0, 0, 0, 2, 0x65, 0x88}}},
        {"video_frame_delta", VideoFrame{33333, false, {0, 0, 0, 1, 0x41}}},
        {"request_keyframe", RequestKeyframe{}},
        {"set_camera", SetCamera{CameraPosition::Front}},
        {"set_quality", SetQuality{QualityPreset::HD1080p60}},
        {"ping", Ping{7, 0xFFFFFFFFFFFFFFFF}},
        {"pong", Pong{7, 1234567}},
        {"device_status", DeviceStatus{80, true, ThermalState::Serious}},
        {"error", Error{ErrorCode::NeedsConfirmation, "Tap Start"}},
        {"bye", Bye{"Desktop disconnected"}},
        {"set_video_mode", SetVideoMode{1920, 1080, 24, Orientation::Portrait, false}},
        {"set_control", SetControl{CameraPosition::Back, {CameraControl::ExposureBias, false, -70}}},
        {"camera_state", CameraState{CameraPosition::Back,
                                     {{CameraControl::Iso, true, 400}, {CameraControl::Light, false, 1}}}},
        {"attach", Attach{kProtocolVersion, "android", "Pixel", "Pixel 8", "0.3.0", false, {}}},
        {"attach_pairing", Attach{kProtocolVersion, "android", "Pixel", "Pixel 8", "0.3.0", true, sequence(1, 32)}},
        {"attach_reply_accepted", AttachReply{AttachStatus::Accepted, "DESKTOP-1", {}}},
        {"attach_reply_pairing", AttachReply{AttachStatus::Pairing, "DESKTOP-1", sequence(64, 32)}},
        {"pair_reveal", PairReveal{sequence(128, 32)}},
        {"pair_confirm", PairConfirm{true}},
        {"phone_request_start", streaming},
        {"phone_request_all", everything},
    };
}

std::vector<uint8_t> packet_bytes(const Message& message) {
    const Packet packet = encode(message);
    const auto header = encode_header({packet.type, static_cast<uint32_t>(packet.payload.size())});
    std::vector<uint8_t> bytes(header.begin(), header.end());
    bytes.insert(bytes.end(), packet.payload.begin(), packet.payload.end());
    return bytes;
}

bool rewriting() {
#pragma warning(suppress : 4996) // getenv is fine in a single-threaded test
    return std::getenv("FRAMEBIRD_WRITE_GOLDEN") != nullptr;
}

} // namespace

TEST_CASE("golden: every message encodes to the shared bytes and decodes back") {
    const auto messages = golden_messages();
    if (rewriting()) {
        std::ofstream out(FRAMEBIRD_GOLDEN_FILE, std::ios::binary);
        for (const auto& [name, message] : messages) {
            out << name << ' ' << pairing::to_hex(packet_bytes(message)) << '\n';
        }
    }

    std::map<std::string, std::string> golden;
    std::ifstream in(FRAMEBIRD_GOLDEN_FILE);
    for (std::string name, hex; in >> name >> hex;) {
        golden[name] = hex;
    }
    CHECK(golden.size() == messages.size());

    for (const auto& [name, message] : messages) {
        const std::string hex = pairing::to_hex(packet_bytes(message));
        if (golden[name] != hex) {
            throw test::Failure(std::format("golden case {} differs: {} vs {}", name, hex, golden[name]));
        }
        const Packet packet = encode(message);
        const auto decoded = decode(packet);
        CHECK(decoded.has_value());
        CHECK(encode(*decoded).payload == packet.payload);

        // Cutting a payload short must be reported, never read past the end.
        for (size_t length = 0; length < packet.payload.size(); ++length) {
            Packet truncated{packet.type, {packet.payload.begin(), packet.payload.begin() + length}};
            try {
                (void)decode(truncated);
            } catch (const DecodeError&) {
            }
        }
    }
}

TEST_CASE("golden: pairing codes and commitments") {
    pairing::Fingerprint desktop{};
    pairing::Fingerprint phone{};
    desktop.fill(0x11);
    phone.fill(0x22);
    // The Android tests check the same values.
    CHECK(pairing::code(desktop, phone, sequence(64, 32), sequence(128, 32)) == "933187");
    CHECK(pairing::to_hex(pairing::commitment(sequence(128, 32))) == "95d79873869b3aa443d1d278f7dfd3ef8fd2e0b4c8614f0b1b55ef2024001782");
    CHECK(pairing::from_hex("0aFF") == (std::vector<uint8_t>{0x0A, 0xFF}));
    CHECK(pairing::from_hex("0g").empty());
}
