#include "framebird/session/quality.hpp"

#include <algorithm>
#include <format>

namespace framebird {

using protocol::CameraCapabilities;
using protocol::CameraPosition;
using protocol::ModeCapability;
using protocol::QualityPreset;
using protocol::SetVideoMode;

namespace {

uint16_t limit_at(const std::vector<ModeLimit>& limits, uint16_t height) {
    const auto it = std::ranges::find(limits, height, &ModeLimit::height);
    return it != limits.end() ? it->max_fps : 0;
}

uint16_t phone_max_fps(const CameraCapabilities& camera, uint16_t height) {
    uint16_t fps = 0;
    for (const ModeCapability& mode : camera.modes) {
        if (mode.height == height) {
            fps = std::max(fps, mode.max_fps);
        }
    }
    return fps;
}

uint16_t width_for(uint16_t height) {
    return static_cast<uint16_t>(height * 16 / 9);
}

} // namespace

VideoMode video_mode_for(QualityPreset preset, Transport transport) {
    switch (preset) {
    case QualityPreset::HD720p30: return {1280, 720, 30};
    case QualityPreset::HD1080p30: return {1920, 1080, 30};
    case QualityPreset::HD1080p60: return {1920, 1080, 60};
    case QualityPreset::Auto: break;
    }
    return transport == Transport::Usb ? VideoMode{1920, 1080, 30} : VideoMode{1280, 720, 30};
}

std::vector<ModeLimit> connection_limits(Transport /*transport*/) {
    return {{720, 60}, {1080, 60}, {1440, 60}, {2160, 60}};
}

VideoPath::VideoPath(CameraCapabilities camera, Transport transport, std::vector<ModeLimit> output,
                     bool from_presets)
    : camera_(std::move(camera)), transport_(transport), from_presets_(from_presets),
      connection_(connection_limits(transport)), output_(std::move(output)) {}

uint16_t VideoPath::max_fps(uint16_t height) const {
    return std::min({phone_max_fps(camera_, height), limit_at(connection_, height), limit_at(output_, height)});
}

Availability VideoPath::check(uint16_t height, uint16_t fps) const {
    const std::string size = resolution_label(height);
    const uint16_t phone = phone_max_fps(camera_, height);
    if (from_presets_ && (phone == 0 || fps > phone)) {
        // An older iPhone app only knows a few presets; the camera itself may well do more.
        return {Limiter::Phone, fps > phone && phone != 0
                                    ? std::format("Update Framebird on the iPhone for {} fps at {}", fps, size)
                                    : std::format("Update Framebird on the iPhone for {}", size)};
    }
    if (phone == 0) {
        return {Limiter::Phone, std::format("This camera can't capture {}", size)};
    }
    if (fps > phone) {
        return {Limiter::Phone, std::format("This camera tops out at {} fps at {}", phone, size)};
    }

    const uint16_t output = limit_at(output_, height);
    if (output == 0) {
        return {Limiter::Output, std::format("Framebird Camera can't deliver {}", size)};
    }
    if (fps > output) {
        return {Limiter::Output, std::format("Framebird Camera delivers up to {} fps at {}", output, size)};
    }

    const uint16_t connection = limit_at(connection_, height);
    const std::string_view link = transport_ == Transport::WiFi ? "needs a USB connection" : "isn't offered over USB";
    if (connection == 0) {
        return {Limiter::Connection, std::format("{} {}", size, link)};
    }
    if (fps > connection) {
        return {Limiter::Connection, std::format("{} fps at {} {}", fps, size, link)};
    }
    return {};
}

uint16_t VideoPath::auto_height(uint16_t fps) const {
    const uint16_t preferred = transport_ == Transport::Usb ? 1080 : 720;
    const uint16_t needed = fps ? fps : uint16_t{1};
    for (auto it = kResolutions.rbegin(); it != kResolutions.rend(); ++it) {
        if (*it <= preferred && max_fps(*it) >= needed) {
            return *it;
        }
    }
    // Nothing at or below the preference: take the smallest size that works at all.
    for (const uint16_t height : kResolutions) {
        if (max_fps(height) >= needed) {
            return height;
        }
    }
    return fps ? auto_height() : uint16_t{720};
}

ResolvedVideo VideoPath::resolve(const VideoChoice& choice) const {
    ResolvedVideo out;
    uint16_t height = 0;
    if (choice.height) {
        const Availability size = check(choice.height);
        if (size.ok()) {
            height = choice.height;
        } else {
            out.fallback = size.reason;
        }
    }
    if (!height) {
        height = auto_height(out.fallback.empty() ? choice.fps : uint16_t{0});
    }

    const uint16_t highest = max_fps(height);
    const uint16_t automatic = highest ? std::min(kAutoFrameRate, highest) : kAutoFrameRate;
    uint16_t fps = automatic;
    if (choice.fps) {
        if (choice.fps <= highest) {
            fps = choice.fps;
        } else if (out.fallback.empty()) {
            out.fallback = check(height, choice.fps).reason;
        }
    }

    out.mode = SetVideoMode{width_for(height), height, fps, choice.orientation, choice.height == 0 || choice.fps == 0};
    return out;
}

VideoPath video_path(const protocol::HelloAck& device, CameraPosition camera, Transport transport,
                     std::vector<ModeLimit> output) {
    if (device.capabilities.empty()) {
        return {capabilities_from_presets(camera, device.presets), transport, std::move(output), true};
    }
    const CameraCapabilities* listed = device.capabilities_for(camera);
    return {listed ? *listed : CameraCapabilities{camera, {}, {}}, transport, std::move(output)};
}

CameraCapabilities capabilities_from_presets(CameraPosition camera, const std::vector<QualityPreset>& presets) {
    CameraCapabilities capabilities{camera, {}, {}};
    for (const QualityPreset preset : presets) {
        if (preset != QualityPreset::Auto) {
            const VideoMode mode = video_mode_for(preset, Transport::Usb);
            capabilities.modes.push_back({mode.width, mode.height, mode.fps});
        }
    }
    if (capabilities.modes.empty()) {
        capabilities.modes = {{1280, 720, 30}, {1920, 1080, 30}};
    }
    return capabilities;
}

QualityPreset preset_for(const SetVideoMode& mode) {
    if (mode.height >= 1080) {
        return mode.fps > 30 ? QualityPreset::HD1080p60 : QualityPreset::HD1080p30;
    }
    return QualityPreset::HD720p30;
}

std::string resolution_label(uint16_t height) {
    if (height == 0) {
        return "Auto";
    }
    return height == 2160 ? "4K" : std::format("{}p", height);
}

std::string resolution_name(uint16_t height) {
    switch (height) {
    case 720: return "HD";
    case 1080: return "FHD";
    case 1440: return "QHD";
    case 2160: return "UHD";
    default: return {};
    }
}

std::string frame_rate_label(uint16_t fps) {
    return fps == 0 ? "Auto" : std::format("{} fps", fps);
}

} // namespace framebird
