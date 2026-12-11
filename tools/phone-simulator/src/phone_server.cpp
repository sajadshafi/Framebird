#include "phone_server.h"

#include "h264_encoder.h"
#include "test_pattern.h"

#include <framebird/session/quality.hpp>
#include <framebird/util/log.hpp>
#include <framebird/video/avc.hpp>

#include <algorithm>
#include <chrono>

namespace framebird::sim {

using namespace std::chrono_literals;
using namespace protocol;

namespace {

constexpr auto kStatusInterval = 5s;

// Roughly what a recent iPhone offers: up to 4K at 60 fps on the rear camera, 4K at 30 on the front.
std::vector<CameraCapabilities> simulated_capabilities() {
    constexpr uint8_t kAuto = ControlRange::kHasAuto;
    return {
        {CameraPosition::Back,
         {{1280, 720, 60}, {1920, 1080, 60}, {2560, 1440, 60}, {3840, 2160, 60}},
         {{CameraControl::ExposureTime, kAuto | ControlRange::kLogScale, 14, 33333, 1, 16667},
          {CameraControl::Iso, kAuto, 32, 3072, 1, 100},
          {CameraControl::ExposureBias, 0, -800, 800, 10, 0},
          {CameraControl::WhiteBalance, kAuto, 2500, 8000, 50, 5000},
          {CameraControl::Tint, 0, -150, 150, 1, 0},
          {CameraControl::Focus, kAuto, 0, 100, 1, 50},
          {CameraControl::Zoom, 0, 100, 1000, 10, 100},
          {CameraControl::Light, 0, 0, 4, 1, 0},
          {CameraControl::Mirror, 0, 0, 1, 1, 0},
          {CameraControl::Flip, 0, 0, 1, 1, 0}}},
        {CameraPosition::Front,
         {{1280, 720, 60}, {1920, 1080, 60}, {2560, 1440, 60}, {3840, 2160, 30}},
         {{CameraControl::ExposureTime, kAuto | ControlRange::kLogScale, 14, 33333, 1, 16667},
          {CameraControl::Iso, kAuto, 32, 2048, 1, 100},
          {CameraControl::ExposureBias, 0, -800, 800, 10, 0},
          {CameraControl::WhiteBalance, kAuto, 2500, 8000, 50, 5000},
          {CameraControl::Tint, 0, -150, 150, 1, 0},
          {CameraControl::Zoom, 0, 100, 500, 10, 100},
          {CameraControl::Mirror, 0, 0, 1, 1, 0},
          {CameraControl::Flip, 0, 0, 1, 1, 0}}},
    };
}

// What an automatic control would read right now.
int32_t automatic_reading(CameraControl control) {
    switch (control) {
    case CameraControl::Iso: return 320;
    case CameraControl::WhiteBalance: return 4650;
    case CameraControl::Focus: return 42;
    case CameraControl::ExposureTime: return 16667;
    default: return 0;
    }
}

uint32_t bitrate_for(const VideoMode& mode) {
    // Roughly what the iPhone app targets: ~0.07 bits per pixel per frame.
    return static_cast<uint32_t>(static_cast<double>(mode.width) * mode.height * mode.fps * 0.07);
}

struct EncodedUnit {
    std::vector<uint8_t> sps;
    std::vector<uint8_t> pps;
    std::vector<uint8_t> avcc;
    bool keyframe = false;
};

// Splits encoder output into parameter sets and an AVCC access unit, like VideoToolbox delivers.
EncodedUnit repackage(std::span<const uint8_t> annexb) {
    EncodedUnit unit;
    for (const auto nal : avc::split_annexb(annexb)) {
        switch (avc::nal_type(nal[0])) {
        case avc::NalType::Sps: unit.sps.assign(nal.begin(), nal.end()); break;
        case avc::NalType::Pps: unit.pps.assign(nal.begin(), nal.end()); break;
        case avc::NalType::AccessUnitDelimiter: break;
        case avc::NalType::Idr:
            unit.keyframe = true;
            avc::append_avcc_nal(unit.avcc, nal);
            break;
        default: avc::append_avcc_nal(unit.avcc, nal); break;
        }
    }
    return unit;
}

} // namespace

PhoneServer::PhoneServer(PhoneOptions options)
    : options_(std::move(options)), listener_(net::Listener::bind_tcp(options_.port)) {}

void PhoneServer::run() {
    log_info("simulated iPhone \"{}\" listening on port {}", options_.device_name, listener_.port());
    for (;;) {
        try {
            serve(listener_.accept());
        } catch (const std::exception& error) {
            log_warning("connection ended: {}", error.what());
        }
    }
}

void PhoneServer::update(const std::function<void(StreamSettings&)>& change) {
    std::scoped_lock lock(mutex_);
    change(settings_);
}

PhoneServer::StreamSettings PhoneServer::settings() const {
    std::scoped_lock lock(mutex_);
    return settings_;
}

CameraState PhoneServer::camera_state() const {
    const StreamSettings s = settings();
    CameraState state{s.camera, {}};
    for (const CameraCapabilities& camera : simulated_capabilities()) {
        if (camera.camera != s.camera) {
            continue;
        }
        for (const ControlRange& range : camera.controls) {
            ControlValue value{range.control, range.has_auto(), range.default_value};
            const auto set = std::ranges::find_if(s.controls, [&](const SetControl& c) {
                return c.camera == s.camera && c.setting.control == range.control;
            });
            if (set != s.controls.end()) {
                value = set->setting;
                if (!value.automatic) {
                    value.value = std::clamp(value.value, range.min, range.max);
                }
            }
            if (value.automatic) {
                value.value = automatic_reading(range.control);
            }
            state.controls.push_back(value);
        }
    }
    return state;
}

void PhoneServer::serve(net::Socket socket) {
    log_info("desktop connected");
    MessageChannel channel(std::move(socket));
    update([](StreamSettings& s) { s = {}; });

    std::jthread streamer([this, &channel](std::stop_token stop) { stream_loop(stop, channel); });

    for (;;) {
        auto message = channel.receive(1s);
        if (!message) {
            continue;
        }
        if (const auto* hello = std::get_if<Hello>(&*message)) {
            log_info("hello from {}", hello->client_name);
            channel.send(HelloAck{kProtocolVersion,
                                  options_.device_name,
                                  "Simulator",
                                  {CameraPosition::Back, CameraPosition::Front},
                                  {QualityPreset::Auto, QualityPreset::HD720p30, QualityPreset::HD1080p30,
                                   QualityPreset::HD1080p60},
                                  simulated_capabilities(),
                                  "Simulator"});
        } else if (const auto* start = std::get_if<StartStream>(&*message)) {
            update([&](StreamSettings& s) {
                s.streaming = true;
                s.camera = start->camera;
                s.quality = start->quality;
                ++s.generation;
            });
            channel.send(camera_state());
        } else if (const auto* mode = std::get_if<SetVideoMode>(&*message)) {
            log_info("video mode {}x{} @ {} fps{}{}", mode->width, mode->height, mode->fps,
                     mode->orientation == Orientation::Portrait ? ", portrait" : "", mode->adaptive ? ", adaptive" : "");
            update([&](StreamSettings& s) {
                if (s.mode != *mode) {
                    s.mode = *mode;
                    ++s.generation;
                }
            });
        } else if (const auto* control = std::get_if<SetControl>(&*message)) {
            log_info("{} {}: {}", to_string(control->camera), to_string(control->setting.control),
                     control->setting.automatic ? "auto" : std::to_string(control->setting.value));
            update([&](StreamSettings& s) {
                std::erase_if(s.controls, [&](const SetControl& c) {
                    return c.camera == control->camera && c.setting.control == control->setting.control;
                });
                s.controls.push_back(*control);
            });
            if (settings().streaming && settings().camera == control->camera) {
                channel.send(camera_state());
            }
        } else if (std::holds_alternative<StopStream>(*message)) {
            update([](StreamSettings& s) { s.streaming = false; });
        } else if (const auto* camera = std::get_if<SetCamera>(&*message)) {
            update([&](StreamSettings& s) {
                s.camera = camera->camera;
                ++s.generation;
            });
            if (settings().streaming) {
                channel.send(camera_state());
            }
        } else if (const auto* quality = std::get_if<SetQuality>(&*message)) {
            update([&](StreamSettings& s) {
                s.quality = quality->quality;
                ++s.generation;
            });
        } else if (std::holds_alternative<RequestKeyframe>(*message)) {
            keyframe_requested_ = true;
        } else if (const auto* ping = std::get_if<Ping>(&*message)) {
            channel.send(Pong{ping->nonce, ping->sent_us});
        } else if (std::holds_alternative<Bye>(*message)) {
            log_info("desktop said goodbye");
            return;
        }
    }
}

void PhoneServer::stream_loop(std::stop_token stop, MessageChannel& channel) {
    std::unique_ptr<H264Encoder> encoder;
    uint64_t built_generation = ~0ull;
    VideoMode mode;
    bool format_sent = false;
    uint64_t frame_index = 0;
    std::vector<uint8_t> picture;
    uint8_t battery = 87;

    auto next_frame = std::chrono::steady_clock::now();
    auto next_status = next_frame;

    try {
        while (!stop.stop_requested()) {
            const StreamSettings s = settings();
            const auto now = std::chrono::steady_clock::now();

            if (now >= next_status) {
                channel.send(DeviceStatus{battery, false, ThermalState::Nominal});
                battery = battery > 20 ? static_cast<uint8_t>(battery - 1) : 87;
                next_status = now + kStatusInterval;
            }

            if (!s.streaming) {
                encoder.reset();
                built_generation = ~0ull;
                std::this_thread::sleep_for(20ms);
                next_frame = std::chrono::steady_clock::now();
                continue;
            }

            if (s.generation != built_generation) {
                if (s.mode) {
                    // Portrait swaps the landscape size the desktop asks for.
                    const bool portrait = s.mode->orientation == Orientation::Portrait;
                    mode = {portrait ? s.mode->height : s.mode->width, portrait ? s.mode->width : s.mode->height,
                            s.mode->fps};
                } else {
                    // The simulator behaves like a Wi-Fi phone, so Auto means 720p.
                    mode = video_mode_for(s.quality, Transport::WiFi);
                }
                encoder = std::make_unique<H264Encoder>(mode.width, mode.height, mode.fps, bitrate_for(mode));
                built_generation = s.generation;
                format_sent = false;
                log_info("streaming {}x{} @ {} fps ({})", mode.width, mode.height, mode.fps, to_string(s.camera));
            }
            if (keyframe_requested_.exchange(false)) {
                encoder->force_keyframe();
            }

            draw_test_pattern(picture, mode.width, mode.height, frame_index, s.camera);
            const uint64_t pts_us = frame_index * 1'000'000 / mode.fps;
            ++frame_index;

            for (const auto& annexb : encoder->encode(picture, pts_us)) {
                EncodedUnit unit = repackage(annexb);
                if (!format_sent) {
                    if (unit.sps.empty() || unit.pps.empty()) {
                        continue; // wait for the first keyframe's parameter sets
                    }
                    channel.send(StreamFormat{VideoCodec::H264, static_cast<uint16_t>(mode.width),
                                              static_cast<uint16_t>(mode.height), static_cast<uint16_t>(mode.fps),
                                              unit.sps, unit.pps});
                    format_sent = true;
                }
                if (!unit.avcc.empty()) {
                    channel.send(VideoFrame{pts_us, unit.keyframe, std::move(unit.avcc)});
                }
            }

            // Pace to the frame rate; if we fell behind, don't try to catch up in a burst.
            next_frame += std::chrono::microseconds(1'000'000 / mode.fps);
            if (next_frame < std::chrono::steady_clock::now()) {
                next_frame = std::chrono::steady_clock::now();
            }
            std::this_thread::sleep_until(next_frame);
        }
    } catch (const std::exception& error) {
        log_debug("stream stopped: {}", error.what());
    }
}

} // namespace framebird::sim
