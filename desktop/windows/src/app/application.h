#pragma once

#include "app/cable_link.h"
#include "app/device_directory.h"
#include "app/phone_receiver.h"
#include "app/settings.h"
#include "app/ui_dispatcher.h"
#include "app/view_state.h"
#include "ui/main_window.h"
#include "vcam/camera_sink.h"
#include "vcam/virtual_camera.h"
#include "video/frame_store.h"
#include "video/preview_sink.h"
#include "video/video_pipeline.h"

#include <framebird/session/session.hpp>

#include <atomic>
#include <mutex>
#include <optional>
#include <string>

namespace framebird::app {

struct LaunchOptions {
    // Skips discovery and connects straight to this endpoint (development aid).
    std::optional<DeviceEndpoint> manual_endpoint;
    // Treats Android emulators like phones on a cable (development aid).
    bool cable_to_emulators = false;
};

// Composition root: owns discovery, the session, the video pipeline and the
// window, and translates between them. All ViewState changes happen on the UI thread.
class Application final : public SessionObserver, public ViewActions {
public:
    explicit Application(LaunchOptions options);
    ~Application() override;

    int run(HINSTANCE instance, int show_command);

private:
    // SessionObserver (worker thread)
    void on_state_changed(SessionState state, const std::string& detail) override;
    void on_device_info(const protocol::HelloAck& info) override;
    void on_stream_format(const protocol::StreamFormat& format) override;
    void on_camera_state(const protocol::CameraState& state) override;
    void on_video_frame(const protocol::VideoFrame& frame) override;
    void on_device_status(const protocol::DeviceStatus& status) override;
    void on_stats(const SessionStats& stats) override;
    void on_remote_error(const protocol::Error& error) override;
    void on_phone_request(const protocol::PhoneRequest& request) override;

    // ViewActions (UI thread)
    void toggle_streaming() override;
    void retry() override;
    void select_device(const std::string& id) override;
    void select_camera(protocol::CameraPosition camera) override;
    void select_resolution(uint16_t height) override;
    void select_frame_rate(uint16_t fps) override;
    void select_orientation(protocol::Orientation orientation) override;
    void select_video(const VideoChoice& choice) override;
    void set_control(const protocol::ControlValue& setting) override;
    void reset_controls() override;
    void dismiss_notice() override;
    void set_always_on_top(bool enabled) override;
    void set_preview_visible(bool visible) override;
    void set_up_camera() override;
    void rename_camera(const std::string& name) override;
    void set_accept_phones(bool enabled) override;
    void set_confirm_new_phones(bool enabled) override;
    void forget_phone(const pairing::Fingerprint& phone) override;

    void on_devices_changed(std::vector<DeviceEndpoint> devices);
    void on_phone_attached(const DeviceEndpoint& endpoint);
    void publish_devices();
    void drop_attached_phone();
    std::string start_receiver();
    void update_receiver_view();
    void connect_to(const DeviceEndpoint& endpoint);
    void auto_connect();
    void refresh();

    void start_virtual_camera(bool offer_setup);
    [[nodiscard]] std::wstring camera_name() const;

    LaunchOptions options_;
    Settings settings_;
    ViewState view_;
    UiDispatcher dispatcher_;

    video::FrameStore frames_;
    video::PreviewSink preview_;
    vcam::CameraSink camera_sink_;
    video::VideoPipeline pipeline_;
    std::atomic<uint64_t> last_keyframe_request_us_{0};
    int slow_seconds_ = 0; // consecutive stats windows well below the stream's frame rate

    ui::MainWindow window_;
    DeviceDirectory directory_;
    std::vector<DeviceEndpoint> discovered_;         // iPhones, from the directory
    std::optional<DeviceEndpoint> attached_;         // the Android phone connected to this computer, if any
    std::mutex session_info_mutex_;                  // guards the two below, read by receiver threads
    SessionState session_state_ = SessionState::Idle;
    std::string session_endpoint_;
    PhoneReceiver receiver_;
    CableLink cable_;
    vcam::VirtualCamera virtual_camera_;
    Session session_; // last: stopped first on destruction, before what it calls into
};

} // namespace framebird::app
