#pragma once

#include "vcam/virtual_camera.h"

#include <framebird/protocol/messages.hpp>
#include <framebird/session/session.hpp>

#include <optional>
#include <string>
#include <vector>

namespace framebird::app {

// Everything the main window needs to draw itself. Owned by Application and
// only touched on the UI thread.
struct ViewState {
    SessionState session = SessionState::Idle;
    std::string detail; // explanation for Reconnecting / Failed

    std::vector<DeviceEndpoint> devices;
    std::optional<DeviceEndpoint> current;
    std::string device_name; // from HelloAck once connected
    bool usb_available = true;

    std::vector<protocol::CameraPosition> cameras;
    std::vector<protocol::QualityPreset> presets;
    protocol::CameraPosition camera = protocol::CameraPosition::Back;
    protocol::QualityPreset quality = protocol::QualityPreset::Auto;

    std::optional<protocol::StreamFormat> format;
    std::optional<protocol::DeviceStatus> device_status;
    SessionStats stats;
    bool always_on_top = false;

    // The "Framebird Camera" device other apps select.
    vcam::CameraStatus camera_status = vcam::CameraStatus::NotInstalled;
    std::string camera_name;   // as other apps list it
    std::string camera_detail; // explanation for Failed

    [[nodiscard]] bool connected() const {
        return session == SessionState::Ready || session == SessionState::Streaming;
    }
};

// User intents raised by the window. Implemented by Application.
class ViewActions {
public:
    virtual ~ViewActions() = default;
    virtual void toggle_streaming() = 0;
    virtual void retry() = 0;
    virtual void select_device(const std::string& id) = 0;
    virtual void select_camera(protocol::CameraPosition camera) = 0;
    virtual void select_quality(protocol::QualityPreset quality) = 0;
    virtual void set_always_on_top(bool enabled) = 0;
    virtual void set_preview_visible(bool visible) = 0; // false while minimized
    virtual void set_up_camera() = 0;
    virtual void rename_camera(const std::string& name) = 0; // empty: back to the default name
};

} // namespace framebird::app
