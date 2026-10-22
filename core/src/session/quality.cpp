#include "framebird/session/quality.hpp"

namespace framebird {

using protocol::QualityPreset;

VideoMode video_mode_for(QualityPreset preset, Transport transport) {
    switch (preset) {
    case QualityPreset::HD720p30: return {1280, 720, 30};
    case QualityPreset::HD1080p30: return {1920, 1080, 30};
    case QualityPreset::HD1080p60: return {1920, 1080, 60};
    case QualityPreset::Auto: break;
    }
    return transport == Transport::Usb ? VideoMode{1920, 1080, 30} : VideoMode{1280, 720, 30};
}

std::string quality_label(QualityPreset preset) {
    switch (preset) {
    case QualityPreset::HD720p30: return "720p · 30 fps";
    case QualityPreset::HD1080p30: return "1080p · 30 fps";
    case QualityPreset::HD1080p60: return "1080p · 60 fps";
    case QualityPreset::Auto: break;
    }
    return "Auto";
}

} // namespace framebird
