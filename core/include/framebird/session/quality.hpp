#pragma once

#include "framebird/protocol/messages.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace framebird {

enum class Transport { Usb, WiFi };

struct VideoMode {
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t fps = 0;
};

// The concrete mode a preset asks for. `Auto` resolves per transport: USB has
// headroom for 1080p, Wi-Fi starts at 720p for stability.
VideoMode video_mode_for(protocol::QualityPreset preset, Transport transport);

// The resolutions and frame rates offered, as heights of 16:9 landscape sizes.
inline constexpr std::array<uint16_t, 4> kResolutions{720, 1080, 1440, 2160};
inline constexpr std::array<uint16_t, 3> kFrameRates{24, 30, 60};
inline constexpr uint16_t kAutoFrameRate = 30;

// Resolution and frame rate as the user picked them; 0 means Auto. The two are
// independent: any combination the whole path carries can be chosen.
struct VideoChoice {
    uint16_t height = 0;
    uint16_t fps = 0;
    protocol::Orientation orientation = protocol::Orientation::Landscape;

    bool operator==(const VideoChoice&) const = default;
};

// The highest frame rate one part of the live path sustains at a height.
// Heights that aren't listed aren't carried at all.
struct ModeLimit {
    uint16_t height = 0;
    uint16_t max_fps = 0;
};

// What a USB or Wi-Fi link is allowed to carry. Both offer every mode: a link
// that can't keep up shows up as dropped frames, which the app reports with a
// lighter setting on offer, rather than hiding modes that usually work.
std::vector<ModeLimit> connection_limits(Transport transport);

// Which part of the path rules a combination out.
enum class Limiter { None, Phone, Connection, Output };

struct Availability {
    Limiter limiter = Limiter::None;
    std::string reason; // short and user-facing, e.g. "This camera can't capture 4K"

    [[nodiscard]] bool ok() const { return limiter == Limiter::None; }
};

struct ResolvedVideo {
    protocol::SetVideoMode mode;
    // Why the choice couldn't be used as it is. Empty when it was.
    std::string fallback;
};

// The complete live path for one camera: what the phone captures, what the
// connection carries and what the desktop output (preview and virtual camera)
// delivers. Only combinations all three sustain are offered.
class VideoPath {
public:
    // `from_presets`: the phone app predates capabilities, so its limits are only
    // what its presets cover and an update would offer more.
    VideoPath(protocol::CameraCapabilities camera, Transport transport, std::vector<ModeLimit> output,
              bool from_presets = false);

    // Highest frame rate at `height` along the whole path; 0 if it isn't carried.
    [[nodiscard]] uint16_t max_fps(uint16_t height) const;
    // `fps` 0 checks only the resolution.
    [[nodiscard]] Availability check(uint16_t height, uint16_t fps = 0) const;
    // The resolution Auto picks: 1080p over USB and 720p over Wi-Fi, or the
    // largest carried size below that.
    [[nodiscard]] uint16_t auto_height(uint16_t fps = 0) const;
    // Turns a choice into a mode. An unavailable part falls back to Auto, and
    // `fallback` says why.
    [[nodiscard]] ResolvedVideo resolve(const VideoChoice& choice) const;

private:
    protocol::CameraCapabilities camera_;
    Transport transport_;
    bool from_presets_;
    std::vector<ModeLimit> connection_;
    std::vector<ModeLimit> output_;
};

// The path for `camera` on a connected phone. Phones that predate capabilities
// get them from their presets.
VideoPath video_path(const protocol::HelloAck& device, protocol::CameraPosition camera, Transport transport,
                     std::vector<ModeLimit> output);

// The modes a phone that only knows presets can produce.
protocol::CameraCapabilities capabilities_from_presets(protocol::CameraPosition camera,
                                                       const std::vector<protocol::QualityPreset>& presets);
// The preset closest to `mode`, for phones that only know presets.
protocol::QualityPreset preset_for(const protocol::SetVideoMode& mode);

// Labels for menus: "Auto", "720p", "1080p", "1440p", "4K"; "30 fps".
std::string resolution_label(uint16_t height);
// The common name of a resolution: "HD", "FHD", "QHD", "UHD".
std::string resolution_name(uint16_t height);
std::string frame_rate_label(uint16_t fps);

} // namespace framebird
