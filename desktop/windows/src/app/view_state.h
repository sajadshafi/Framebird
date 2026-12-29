#pragma once

#include "app/trusted_phones.h"
#include "vcam/virtual_camera.h"

#include <framebird/protocol/messages.hpp>
#include <framebird/session/quality.hpp>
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
    protocol::HelloAck device_info; // what the phone offers, from the handshake
    protocol::CameraPosition camera = protocol::CameraPosition::Back;
    VideoChoice video;
    std::vector<ModeLimit> output_limits; // what the preview and the virtual camera deliver
    // The active camera's adjustments, as the phone last reported them (or as just set).
    std::optional<protocol::CameraState> camera_state;

    std::optional<protocol::StreamFormat> format;
    std::optional<protocol::DeviceStatus> device_status;
    SessionStats stats;
    bool frames_dropping = false; // delivery has stayed well below the frame rate
    std::string notice;            // brief explanation of an automatic change; dismissed after a while
    bool always_on_top = false;

    // Android phones, which connect to this computer.
    bool accepting_phones = false;
    std::string receiver_address; // for entering by hand on the phone; may be empty
    std::vector<TrustedPhone> paired_phones;

    // The "Framebird Camera" device other apps select.
    vcam::CameraStatus camera_status = vcam::CameraStatus::NotInstalled;
    std::string camera_name;   // as other apps list it
    std::string camera_detail; // explanation for Failed

    [[nodiscard]] bool connected() const {
        return session == SessionState::Ready || session == SessionState::Streaming;
    }

    // The live path for the active camera, which decides the choices offered.
    [[nodiscard]] VideoPath video_path() const {
        return framebird::video_path(device_info, camera, current ? current->transport : Transport::WiFi,
                                     output_limits);
    }
    [[nodiscard]] const protocol::CameraCapabilities* camera_capabilities() const {
        return device_info.capabilities_for(camera);
    }

    // What to call the connected device: "iPhone", or "phone" for one that dialled in.
    [[nodiscard]] std::string device_noun() const { return current ? current->noun() : "iPhone"; }

    // Which Framebird app the connected phone runs, for menus and About. Builds before
    // camera settings report neither a version nor their cameras.
    [[nodiscard]] std::string phone_app_summary() const {
        if (current && current->inbound()) {
            return "Android app " + device_info.app_version;
        }
        const bool reports_cameras = !device_info.capabilities.empty();
        if (!device_info.app_version.empty()) {
            return "iPhone app " + device_info.app_version + (reports_cameras ? "" : " · no camera settings");
        }
        return reports_cameras ? "iPhone app: early camera-settings build (no version)"
                               : "iPhone app: older build without camera settings";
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
    virtual void select_resolution(uint16_t height) = 0; // 0: Auto
    virtual void select_frame_rate(uint16_t fps) = 0;    // 0: Auto
    virtual void select_orientation(protocol::Orientation orientation) = 0;
    virtual void select_video(const VideoChoice& choice) = 0; // resolution, frame rate and orientation at once
    virtual void set_control(const protocol::ControlValue& setting) = 0; // for the active camera
    virtual void reset_controls() = 0;
    virtual void dismiss_notice() = 0;
    virtual void set_always_on_top(bool enabled) = 0;
    virtual void set_preview_visible(bool visible) = 0; // false while minimized
    virtual void set_up_camera() = 0;
    virtual void set_accept_phones(bool enabled) = 0;
    virtual void forget_phone(const pairing::Fingerprint& phone) = 0;
    virtual void rename_camera(const std::string& name) = 0; // empty: back to the default name
};

} // namespace framebird::app
