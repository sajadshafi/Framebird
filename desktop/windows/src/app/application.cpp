#include "app/application.h"

#include "platform/strings.h"

#include <framebird/util/clock.hpp>
#include <framebird/util/log.hpp>

#include <algorithm>

namespace framebird::app {

namespace {

constexpr uint64_t kKeyframeRequestIntervalUs = 500'000;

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

} // namespace

Application::Application(LaunchOptions options)
    : options_(std::move(options)),
      preview_(frames_, [this] { window_.notify_frame_ready(); }),
      window_(*this, view_, frames_, dispatcher_),
      directory_([this](std::vector<DeviceEndpoint> devices) {
          dispatcher_.post([this, devices = std::move(devices)]() mutable { on_devices_changed(std::move(devices)); });
      }),
      session_(session_options(), *this) {
    pipeline_.add_sink(preview_);
}

Application::~Application() {
    session_.disconnect();
}

int Application::run(HINSTANCE instance, int show_command) {
    if (!window_.create(instance, show_command)) {
        return 1;
    }
    dispatcher_.attach(window_.hwnd());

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
