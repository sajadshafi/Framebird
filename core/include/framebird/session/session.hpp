#pragma once

#include "framebird/net/stream.hpp"
#include "framebird/protocol/messages.hpp"
#include "framebird/session/quality.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace framebird {

namespace protocol {
class MessageChannel;
}

// Where to reach a phone. Produced by discovery (Bonjour or usbmux).
struct DeviceEndpoint {
    std::string id;   // stable key, e.g. "usb:<serial>" or "wifi:<instance>"
    std::string name; // shown to the user until the phone reports its own name
    Transport transport = Transport::WiFi;
    std::string host; // Wi-Fi only
    uint16_t port = 0;
    uint32_t usb_device_id = 0; // USB only
    // Set for phones that dial in to this computer (see Receiver) and different for
    // every connection they make, so a phone that comes back counts as moved.
    uint32_t inbound_link = 0;

    [[nodiscard]] bool inbound() const { return inbound_link != 0; }
    // What to call the device in messages. Only iPhones are reached by dialling out.
    [[nodiscard]] const char* noun() const { return inbound() ? "phone" : "iPhone"; }

    bool operator==(const DeviceEndpoint&) const = default;
};

enum class SessionState {
    Idle,         // no device selected
    Connecting,   // first connection attempt and handshake
    Ready,        // connected, camera idle
    Streaming,    // connected, video flowing (or requested)
    Reconnecting, // link dropped, retrying with backoff
    Failed,       // gave up; needs the user to act
};

struct SessionStats {
    double fps = 0;
    double bitrate_kbps = 0;
    double rtt_ms = 0;
    uint64_t frames_received = 0;
};

// Receives session events. Methods run on the session's worker thread, or on
// the thread that issued a command; implementations marshal to their UI thread
// themselves. Commands such as request_keyframe() are fine from a callback, but
// connect() and disconnect() are not: they join the worker thread.
class SessionObserver {
public:
    virtual ~SessionObserver() = default;

    virtual void on_state_changed(SessionState /*state*/, const std::string& /*detail*/) {}
    virtual void on_device_info(const protocol::HelloAck& /*info*/) {}
    virtual void on_stream_format(const protocol::StreamFormat& /*format*/) {}
    virtual void on_camera_state(const protocol::CameraState& /*state*/) {}
    virtual void on_video_frame(const protocol::VideoFrame& /*frame*/) {}
    virtual void on_device_status(const protocol::DeviceStatus& /*status*/) {}
    virtual void on_stats(const SessionStats& /*stats*/) {}
    virtual void on_remote_error(const protocol::Error& /*error*/) {}
    // The user changed something on the phone; apply it with the usual commands.
    virtual void on_phone_request(const protocol::PhoneRequest& /*request*/) {}
};

struct SessionOptions {
    std::string client_name;
    std::string client_id;
    std::chrono::milliseconds connect_timeout{3000};
    std::chrono::milliseconds heartbeat_interval{1000};
    std::chrono::milliseconds link_timeout{5000};
    int max_reconnect_attempts = 8;
    // What this desktop delivers to its preview and to other apps. Together with
    // the phone and the connection it decides which video modes are offered.
    std::vector<ModeLimit> output_limits{{720, 60}, {1080, 60}};
};

// Opens the byte stream to a device. Injectable so tests can use loopback.
using Connector = std::function<std::unique_ptr<net::Stream>(const DeviceEndpoint&, std::chrono::milliseconds timeout)>;

// Connects over usbmux for USB endpoints and plain TCP for Wi-Fi endpoints.
Connector default_connector();

// The desktop side of one phone connection: handshake, heartbeat, commands and
// automatic reconnection. The user's intent (streaming or not, camera, video
// mode, camera adjustments) is remembered and replayed after every reconnect.
class Session {
public:
    Session(SessionOptions options, SessionObserver& observer, Connector connector = default_connector());
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Connects to `endpoint`, replacing any current connection.
    void connect(const DeviceEndpoint& endpoint);
    void disconnect();

    void start_stream();
    void stop_stream();
    void set_camera(protocol::CameraPosition camera);
    void set_video(const VideoChoice& video);
    // Remembered per camera and applied whenever that camera is active.
    void set_control(protocol::CameraPosition camera, const protocol::ControlValue& setting);
    void request_keyframe();

    [[nodiscard]] SessionState state() const;
    [[nodiscard]] std::optional<DeviceEndpoint> endpoint() const;
    [[nodiscard]] bool wants_streaming() const;
    [[nodiscard]] protocol::CameraPosition camera() const;
    [[nodiscard]] VideoChoice video() const;

private:
    enum class LinkEnd { Retry, GiveUp, Stopped };

    void run(std::stop_token stop, DeviceEndpoint endpoint);
    LinkEnd run_link(std::stop_token stop, const DeviceEndpoint& endpoint, std::string& detail);
    // Returns how the link should end, or nullopt to keep reading.
    std::optional<LinkEnd> handle_message(protocol::MessageChannel& channel, const protocol::Message& message,
                                          std::string& detail);
    void handshake(protocol::MessageChannel& channel, std::stop_token stop);
    void apply_desired_state(protocol::MessageChannel& channel);
    // SetVideoMode for the current choice, or SetQuality for phones that only know presets.
    [[nodiscard]] protocol::Message video_message_locked() const;
    [[nodiscard]] protocol::StartStream start_message_locked() const;
    void update_stats(uint64_t now_us);

    void stop_worker();
    void set_state(SessionState state, std::string detail = {});
    void send(const protocol::Message& message);
    void remember_control(const protocol::SetControl& control);
    [[nodiscard]] const char* noun() const; // "iPhone" or "phone"
    std::shared_ptr<protocol::MessageChannel> current_channel() const;
    void set_channel(std::shared_ptr<protocol::MessageChannel> channel);

    SessionOptions options_;
    SessionObserver& observer_;
    Connector connector_;

    mutable std::mutex mutex_;
    std::condition_variable_any wake_;
    SessionState state_ = SessionState::Idle;
    std::optional<DeviceEndpoint> endpoint_;
    std::shared_ptr<protocol::MessageChannel> channel_;
    bool want_streaming_ = false;
    protocol::CameraPosition camera_ = protocol::CameraPosition::Back;
    VideoChoice video_;
    std::vector<protocol::SetControl> controls_; // one per camera and control
    std::optional<protocol::HelloAck> device_;   // from the last handshake
    std::string device_id_;                       // endpoint id the two above belong to

    // Worker-thread-only bookkeeping.
    uint64_t last_received_us_ = 0;
    uint64_t last_ping_us_ = 0;
    uint64_t ping_nonce_ = 0;
    uint64_t window_start_us_ = 0;
    uint64_t window_frames_ = 0;
    uint64_t window_bytes_ = 0;
    SessionStats stats_;

    std::jthread worker_;
};

std::string_view to_string(SessionState state);

} // namespace framebird
