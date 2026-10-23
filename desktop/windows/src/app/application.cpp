#include "app/application.h"

#include "platform/strings.h"
#include "vcam/shared_frames.h"

#include <framebird/util/clock.hpp>
#include <framebird/util/log.hpp>

#include <avrt.h>

#include <algorithm>
#include <format>

namespace framebird::app {

namespace {

constexpr uint64_t kKeyframeRequestIntervalUs = 500'000;
constexpr size_t kMaxCameraNameLength = 64;

std::string computer_name() {
    wchar_t buffer[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    return GetComputerNameW(buffer, &size) ? win::to_utf8(buffer) : "Windows PC";
}

SessionOptions session_options() {
    SessionOptions options;
    options.client_name = computer_name();
    options.client_id = "windows:" + options.client_name;
    return options;
}

// The session worker decodes in real time. Registering it with the multimedia
// scheduler keeps it on schedule when Framebird isn't the foreground app, so
// apps using the virtual camera don't see it slow down. Once per thread.
void register_media_thread() {
    thread_local const HANDLE registration = [] {
        DWORD task_index = 0;
        return AvSetMmThreadCharacteristicsW(L"Capture", &task_index);
    }();
    (void)registration;
}

std::wstring trimmed(std::wstring text) {
    const auto first = text.find_first_not_of(L" \t");
    if (first == std::wstring::npos) {
        return {};
    }
    text = text.substr(first, text.find_last_not_of(L" \t") - first + 1);
    return text.size() > kMaxCameraNameLength ? text.substr(0, kMaxCameraNameLength) : text;
}

} // namespace

Application::Application(LaunchOptions options)
    : options_(std::move(options)),
      settings_(Settings::load()),
      preview_(frames_, [this] { window_.notify_frame_ready(); }),
      window_(*this, view_, frames_, dispatcher_),
      directory_([this](std::vector<DeviceEndpoint> devices) {
          dispatcher_.post([this, devices = std::move(devices)]() mutable { on_devices_changed(std::move(devices)); });
      }),
      virtual_camera_([this](vcam::CameraStatus status, std::string detail) {
          dispatcher_.post([this, status, detail = std::move(detail)] {
              view_.camera_status = status;
              view_.camera_detail = detail;
              refresh();
          });
      }),
      session_(session_options(), *this) {
    pipeline_.add_sink(preview_);
    pipeline_.add_sink(camera_sink_);
    view_.camera_name = win::to_utf8(camera_name());
}

Application::~Application() {
    session_.disconnect();
}

int Application::run(HINSTANCE instance, int show_command) {
    if (!window_.create(instance, show_command)) {
        return 1;
    }
    dispatcher_.attach(window_.hwnd());
    start_virtual_camera(true);

    if (options_.manual_endpoint) {
        view_.devices = {*options_.manual_endpoint};
        connect_to(*options_.manual_endpoint);
    } else {
        directory_.start();
    }
    refresh();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}

// ---- SessionObserver: called on the session worker thread -------------------

void Application::on_state_changed(SessionState state, const std::string& detail) {
    if (state != SessionState::Streaming) {
        camera_sink_.on_stream_reset(); // apps see the idle picture, not a frozen frame
    }
    dispatcher_.post([this, state, detail] {
        view_.session = state;
        view_.detail = detail;
        if (state != SessionState::Streaming) {
            frames_.clear();
            view_.format.reset();
            view_.stats = {};
        }
        refresh();
    });
}

void Application::on_device_info(const protocol::HelloAck& info) {
    dispatcher_.post([this, info] {
        view_.device_name = info.device_name;
        view_.cameras = info.cameras;
        view_.presets = info.presets;
        refresh();
    });
}

void Application::on_stream_format(const protocol::StreamFormat& format) {
    register_media_thread();
    pipeline_.on_stream_format(format);
    dispatcher_.post([this, format] {
        view_.format = format;
        refresh();
    });
}

void Application::on_video_frame(const protocol::VideoFrame& frame) {
    if (pipeline_.on_video_frame(frame)) {
        return;
    }
    // The decoder lost its reference picture: ask for a keyframe, but not on every frame.
    const uint64_t now = monotonic_us();
    if (now - last_keyframe_request_us_ > kKeyframeRequestIntervalUs) {
        last_keyframe_request_us_ = now;
        session_.request_keyframe();
    }
}

void Application::on_device_status(const protocol::DeviceStatus& status) {
    dispatcher_.post([this, status] {
        view_.device_status = status;
        refresh();
    });
}

void Application::on_stats(const SessionStats& stats) {
    dispatcher_.post([this, stats] {
        view_.stats = stats;
        refresh();
    });
}

// ---- ViewActions: called on the UI thread -----------------------------------

void Application::toggle_streaming() {
    if (view_.session == SessionState::Streaming) {
        session_.stop_stream();
    } else if (view_.session == SessionState::Ready) {
        session_.start_stream();
    }
}

void Application::retry() {
    if (view_.current) {
        connect_to(*view_.current);
    } else {
        auto_connect();
    }
}

void Application::select_device(const std::string& id) {
    const auto it = std::ranges::find(view_.devices, id, &DeviceEndpoint::id);
    if (it != view_.devices.end() && (!view_.current || view_.current->id != id)) {
        connect_to(*it);
    }
}

void Application::select_camera(protocol::CameraPosition camera) {
    view_.camera = camera;
    session_.set_camera(camera);
    refresh();
}

void Application::select_quality(protocol::QualityPreset quality) {
    view_.quality = quality;
    session_.set_quality(quality);
    refresh();
}

void Application::set_always_on_top(bool enabled) {
    view_.always_on_top = enabled;
    window_.set_topmost(enabled);
}

void Application::set_preview_visible(bool visible) {
    preview_.set_visible(visible);
}

void Application::set_up_camera() {
    // Elevation is needed only to register the media source; "Try again" after a failure skips it.
    if (vcam::VirtualCamera::install_state() != vcam::InstallState::Installed) {
        if (!vcam::VirtualCamera::install(window_.hwnd())) {
            return; // declined, or it failed; the menu keeps offering it
        }
        settings_.camera_setup_declined = false;
        settings_.save();
    }
    virtual_camera_.publish(camera_name());
}

void Application::rename_camera(const std::string& name) {
    std::wstring wide = trimmed(win::to_wide(name));
    if (wide == vcam::kDefaultCameraName) {
        wide.clear();
    }
    if (wide == settings_.camera_name) {
        return;
    }
    settings_.camera_name = std::move(wide);
    settings_.save();
    view_.camera_name = win::to_utf8(camera_name());

    // Re-publishing under the new name replaces the device. Not set up yet: the name applies once it is.
    if (view_.camera_status == vcam::CameraStatus::Available || view_.camera_status == vcam::CameraStatus::Failed) {
        virtual_camera_.publish(camera_name());
    }
    refresh();
}

// ---- Virtual camera ---------------------------------------------------------

std::wstring Application::camera_name() const {
    return settings_.camera_name.empty() ? std::wstring(vcam::kDefaultCameraName) : settings_.camera_name;
}

void Application::start_virtual_camera(bool offer_setup) {
    if (!vcam::VirtualCamera::supported()) {
        view_.camera_status = vcam::CameraStatus::Unsupported;
        return;
    }

    const vcam::InstallState state = vcam::VirtualCamera::install_state();
    switch (state) {
    case vcam::InstallState::Installed: virtual_camera_.publish(camera_name()); return;
    case vcam::InstallState::NotBundled:
        view_.camera_status = vcam::CameraStatus::Failed;
        view_.camera_detail = "FramebirdCamera.dll is missing next to Framebird.exe. Reinstall Framebird.";
        return;
    case vcam::InstallState::Missing:
    case vcam::InstallState::Outdated: break;
    }

    view_.camera_status = vcam::CameraStatus::NotInstalled;
    const bool outdated = state == vcam::InstallState::Outdated;
    if (!offer_setup || (!outdated && settings_.camera_setup_declined)) {
        return;
    }
    // Ask once the window is up, from the message loop.
    dispatcher_.post([this, outdated] {
        const std::wstring text =
            outdated ? L"Framebird has an updated camera component for Windows.\n\n"
                       L"Windows will ask for permission to install it."
                     : std::format(L"Framebird can add “{}” to Windows, so Teams, Meet, Zoom, OBS and other "
                                   L"apps can use your iPhone as a camera.\n\nWindows will ask for permission once.",
                                   camera_name());
        if (MessageBoxW(window_.hwnd(), text.c_str(), L"Set up Framebird Camera", MB_OKCANCEL | MB_ICONINFORMATION) ==
            IDOK) {
            set_up_camera();
        } else if (!outdated) {
            settings_.camera_setup_declined = true;
            settings_.save();
        }
    });
}

// ---- Discovery --------------------------------------------------------------

void Application::on_devices_changed(std::vector<DeviceEndpoint> devices) {
    view_.devices = std::move(devices);
    view_.usb_available = directory_.usb_available();

    const bool current_listed =
        view_.current && std::ranges::find(view_.devices, view_.current->id, &DeviceEndpoint::id) != view_.devices.end();

    if (view_.session == SessionState::Idle) {
        auto_connect();
    } else if (view_.session == SessionState::Failed && current_listed) {
        // The phone announced itself again (e.g. the app was reopened): try right away.
        connect_to(*view_.current);
    }
    refresh();
}

void Application::auto_connect() {
    if (!view_.devices.empty()) {
        connect_to(view_.devices.front()); // USB entries come first
    }
}

void Application::connect_to(const DeviceEndpoint& endpoint) {
    view_.current = endpoint;
    view_.device_name = endpoint.name;
    view_.cameras.clear();
    view_.presets.clear();
    session_.connect(endpoint);
    refresh();
}

void Application::refresh() {
    window_.invalidate();
}

} // namespace framebird::app
