#pragma once

#include "framebird/protocol/messages.hpp"

#include <cstdint>
#include <string>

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

// Short label for menus, e.g. "Auto", "1080p · 60 fps".
std::string quality_label(protocol::QualityPreset preset);

} // namespace framebird
