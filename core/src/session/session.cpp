#include "framebird/session/session.hpp"

#include "framebird/net/usbmux.hpp"
#include "framebird/protocol/channel.hpp"
#include "framebird/util/clock.hpp"
#include "framebird/util/log.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace framebird {

using namespace std::chrono_literals;
using namespace protocol;

namespace {

constexpr auto kReceivePoll = 200ms;
constexpr auto kHandshakeTimeout = 5s;
constexpr std::array kBackoff = {500ms, 1000ms, 2000ms, 3000ms, 4000ms};

std::chrono::milliseconds backoff_for(int attempt) {
    return kBackoff[std::min<size_t>(static_cast<size_t>(attempt), kBackoff.size() - 1)];
}

template <typename... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

// The phone declined the session in a way retrying can't fix.
class Refused : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

bool is_permanent(ErrorCode code) {
    return code == ErrorCode::Busy || code == ErrorCode::UnsupportedVersion;
}

} // namespace

Connector default_connector() {
    return [](const DeviceEndpoint& endpoint, std::chrono::milliseconds timeout) {
        if (endpoint.inbound()) {
            throw net::NetError("this phone has to connect to the computer");
        }
        return std::make_unique<net::SocketStream>(
            endpoint.transport == Transport::Usb ? usbmux::connect(endpoint.usb_device_id, kDefaultPort)
                                                 : net::Socket::connect_tcp(endpoint.host, endpoint.port, timeout));
    };
}

Session::Session(SessionOptions options, SessionObserver& observer, Connector connector)
    : options_(std::move(options)), observer_(observer), connector_(std::move(connector)) {}

Session::~Session() {
    stop_worker();
}

void Session::connect(const DeviceEndpoint& endpoint) {
    stop_worker();
    {
        std::scoped_lock lock(mutex_);
        if (!device_id_.empty() && device_id_ != endpoint.id) {
            controls_.clear(); // adjustments belong to the phone they were made on
            device_.reset();
        }
        device_id_ = endpoint.id;
        endpoint_ = endpoint;
    }
    set_state(SessionState::Connecting); // before anyone can ask about the old connection
    worker_ = std::jthread([this, endpoint](std::stop_token stop) { run(stop, endpoint); });
}

void Session::disconnect() {
    stop_worker();
    {
        std::scoped_lock lock(mutex_);
        endpoint_.reset();
    }
    set_state(SessionState::Idle);
}

void Session::stop_worker() {
    if (!worker_.joinable()) {
        return;
    }
    worker_.request_stop();
    if (auto channel = current_channel()) {
        try {
            channel->send(Bye{"Desktop disconnected"});
        } catch (const std::exception&) {
            // The link may already be gone; shutting down below is enough.
        }
        channel->shutdown();
    }
    wake_.notify_all();
    worker_.join();
}

void Session::start_stream() {
    StartStream start;
    {
        std::scoped_lock lock(mutex_);
        want_streaming_ = true;
        start = start_message_locked();
    }
    send(start);
    if (state() == SessionState::Ready) {
        set_state(SessionState::Streaming);
    }
}

void Session::stop_stream() {
    {
        std::scoped_lock lock(mutex_);
        want_streaming_ = false;
    }
    send(StopStream{});
    if (state() == SessionState::Streaming) {
        set_state(SessionState::Ready);
    }
}

void Session::set_camera(CameraPosition camera) {
    Message video;
    {
        std::scoped_lock lock(mutex_);
        camera_ = camera;
        video = video_message_locked();
    }
    // Cameras differ in what they capture, so the mode is resolved again. The
    // phone applies both changes in one restart.
    send(SetCamera{camera});
    send(video);
}

void Session::set_video(const VideoChoice& choice) {
    Message video;
    {
        std::scoped_lock lock(mutex_);
        video_ = choice;
        video = video_message_locked();
    }
    send(video);
}

void Session::set_control(CameraPosition camera, const ControlValue& setting) {
    const SetControl message{camera, setting};
    remember_control(message);
    send(message);
}

void Session::remember_control(const SetControl& control) {
    std::scoped_lock lock(mutex_);
    std::erase_if(controls_, [&](const SetControl& c) {
        return c.camera == control.camera && c.setting.control == control.setting.control;
    });
    controls_.push_back(control);
}

const char* Session::noun() const {
    std::scoped_lock lock(mutex_);
    return endpoint_ ? endpoint_->noun() : "iPhone";
}

Message Session::video_message_locked() const {
    const Transport transport = endpoint_ ? endpoint_->transport : Transport::WiFi;
    const HelloAck device = device_.value_or(HelloAck{});
    const SetVideoMode mode = video_path(device, camera_, transport, options_.output_limits).resolve(video_).mode;
    if (device_ && device_->capabilities.empty()) {
        return SetQuality{preset_for(mode)};
    }
    return mode;
}

StartStream Session::start_message_locked() const {
    // Phones that know SetVideoMode ignore the preset once they've had one.
    const Message video = video_message_locked();
    const auto* legacy = std::get_if<SetQuality>(&video);
    return {camera_, legacy ? legacy->quality : QualityPreset::Auto};
}

void Session::request_keyframe() {
    send(RequestKeyframe{});
}

SessionState Session::state() const {
    std::scoped_lock lock(mutex_);
    return state_;
}

std::optional<DeviceEndpoint> Session::endpoint() const {
    std::scoped_lock lock(mutex_);
    return endpoint_;
}

bool Session::wants_streaming() const {
    std::scoped_lock lock(mutex_);
    return want_streaming_;
}

CameraPosition Session::camera() const {
    std::scoped_lock lock(mutex_);
    return camera_;
}

VideoChoice Session::video() const {
    std::scoped_lock lock(mutex_);
    return video_;
}

void Session::set_state(SessionState state, std::string detail) {
    {
        std::scoped_lock lock(mutex_);
        if (state_ == state && detail.empty()) {
            return;
        }
        state_ = state;
    }
    log_info("session: {}{}{}", to_string(state), detail.empty() ? "" : " - ", detail);
    observer_.on_state_changed(state, detail);
}

std::shared_ptr<MessageChannel> Session::current_channel() const {
    std::scoped_lock lock(mutex_);
    return channel_;
}

void Session::set_channel(std::shared_ptr<MessageChannel> channel) {
    std::scoped_lock lock(mutex_);
    channel_ = std::move(channel);
}

void Session::send(const Message& message) {
    auto channel = current_channel();
    if (!channel) {
        return; // not connected: the desired state is replayed on connect
    }
    try {
        channel->send(message);
    } catch (const std::exception& error) {
        // The worker notices the broken link and reconnects.
        log_warning("send {} failed: {}", protocol::to_string(type_of(message)), error.what());
    }
}

void Session::run(std::stop_token stop, DeviceEndpoint endpoint) {
    int attempt = 0;
    bool connected_once = false;

    while (!stop.stop_requested()) {
        set_state(connected_once ? SessionState::Reconnecting : SessionState::Connecting,
                  connected_once ? "Lost the connection. Trying again…" : "");

        std::string detail;
        const LinkEnd end = run_link(stop, endpoint, detail);
        set_channel(nullptr);

        if (end == LinkEnd::Stopped || stop.stop_requested()) {
            return;
        }
        if (end == LinkEnd::GiveUp) {
            set_state(SessionState::Failed, detail);
            return;
        }
        if (last_received_us_ != 0) {
            connected_once = true;
            attempt = 0; // a link that worked earns a fresh retry budget
            last_received_us_ = 0;
        }
        if (++attempt > options_.max_reconnect_attempts) {
            set_state(SessionState::Failed, endpoint.inbound()
                                                ? "The phone didn't come back. Open Framebird on it and tap Connect."
                                            : endpoint.transport == Transport::Usb
                                                ? "Can't reach the iPhone over USB. Check the cable and "
                                                  "make sure Framebird is open on the phone."
                                                : "Can't reach the iPhone over Wi-Fi. Make sure both "
                                                  "devices are on the same network and Framebird is open.");
            return;
        }

        log_info("session: retrying in {} ms ({})", backoff_for(attempt - 1).count(), detail);
        std::unique_lock lock(mutex_);
        wake_.wait_for(lock, stop, backoff_for(attempt - 1), [] { return false; });
    }
}

Session::LinkEnd Session::run_link(std::stop_token stop, const DeviceEndpoint& endpoint, std::string& detail) {
    try {
        auto channel = std::make_shared<MessageChannel>(connector_(endpoint, options_.connect_timeout));
        set_channel(channel);
        if (stop.stop_requested()) {
            return LinkEnd::Stopped;
        }

        handshake(*channel, stop);
        apply_desired_state(*channel);

        const uint64_t start = monotonic_us();
        last_received_us_ = start;
        last_ping_us_ = start;
        window_start_us_ = start;

        while (!stop.stop_requested()) {
            auto message = channel->receive(kReceivePoll);
            const uint64_t now = monotonic_us();

            if (message) {
                last_received_us_ = now;
                if (const auto end = handle_message(*channel, *message, detail)) {
                    return *end;
                }
            } else if (now - last_received_us_ > static_cast<uint64_t>(options_.link_timeout.count()) * 1000) {
                detail = std::format("The {} stopped responding.", noun());
                return LinkEnd::Retry;
            }

            if (now - last_ping_us_ >= static_cast<uint64_t>(options_.heartbeat_interval.count()) * 1000) {
                channel->send(Ping{++ping_nonce_, now});
                last_ping_us_ = now;
            }
            update_stats(now);
        }
        return LinkEnd::Stopped;
    } catch (const Refused& refusal) {
        detail = refusal.what();
        return LinkEnd::GiveUp;
    } catch (const std::exception& error) {
        detail = error.what();
        return stop.stop_requested() ? LinkEnd::Stopped : LinkEnd::Retry;
    }
}

void Session::handshake(MessageChannel& channel, std::stop_token stop) {
    channel.send(Hello{kProtocolVersion, options_.client_name, options_.client_id});

    const auto deadline = std::chrono::steady_clock::now() + kHandshakeTimeout;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
        auto message = channel.receive(kReceivePoll);
        if (!message) {
            continue;
        }
        if (auto* ack = std::get_if<HelloAck>(&*message)) {
            log_info("connected to {} ({})", ack->device_name, ack->device_model);
            {
                std::scoped_lock lock(mutex_);
                device_ = *ack;
            }
            observer_.on_device_info(*ack);
            return;
        }
        if (auto* error = std::get_if<Error>(&*message)) {
            observer_.on_remote_error(*error);
            const std::string reason = protocol::to_string(error->code, noun());
            if (is_permanent(error->code)) {
                throw Refused(reason);
            }
            throw net::NetError(reason);
        }
    }
    throw net::NetError(std::format("The {} didn't answer the handshake.", noun()));
}

void Session::apply_desired_state(MessageChannel& channel) {
    bool streaming;
    Message video;
    std::vector<SetControl> controls;
    StartStream start;
    {
        std::scoped_lock lock(mutex_);
        streaming = want_streaming_;
        video = video_message_locked();
        controls = controls_;
        start = start_message_locked();
    }
    // Mode and adjustments first, so capture starts with them.
    channel.send(video);
    for (const SetControl& control : controls) {
        channel.send(control);
    }
    if (streaming) {
        channel.send(start);
    }
    set_state(streaming ? SessionState::Streaming : SessionState::Ready);
}

std::optional<Session::LinkEnd> Session::handle_message(MessageChannel& channel, const Message& message,
                                                        std::string& detail) {
    using Result = std::optional<LinkEnd>;
    return std::visit(
        Overloaded{
            [&](const VideoFrame& frame) -> Result {
                ++window_frames_;
                window_bytes_ += frame.data.size();
                ++stats_.frames_received;
                observer_.on_video_frame(frame);
                return std::nullopt;
            },
            [&](const StreamFormat& format) -> Result {
                log_info("stream format {}x{} @ {} fps", format.width, format.height, format.fps);
                observer_.on_stream_format(format);
                return std::nullopt;
            },
            [&](const Ping& ping) -> Result {
                channel.send(Pong{ping.nonce, ping.sent_us});
                return std::nullopt;
            },
            [&](const Pong& pong) -> Result {
                stats_.rtt_ms = static_cast<double>(monotonic_us() - pong.sent_us) / 1000.0;
                return std::nullopt;
            },
            [&](const CameraState& state) -> Result {
                observer_.on_camera_state(state);
                return std::nullopt;
            },
            [&](const DeviceStatus& status) -> Result {
                observer_.on_device_status(status);
                return std::nullopt;
            },
            [&](const Error& error) -> Result {
                observer_.on_remote_error(error);
                if (is_permanent(error.code)) {
                    detail = protocol::to_string(error.code, noun());
                    return LinkEnd::GiveUp;
                }
                return std::nullopt;
            },
            [&](const Bye& bye) -> Result {
                detail = bye.reason.empty() ? std::format("The {} closed the connection.", noun()) : bye.reason;
                // An iPhone that comes back is dialled again; one that dials in does so by itself.
                const std::optional<DeviceEndpoint> current = endpoint();
                return current && current->inbound() ? LinkEnd::GiveUp : LinkEnd::Retry;
            },
            [&](const PhoneRequest& request) -> Result {
                observer_.on_phone_request(request);
                return std::nullopt;
            },
            [&](const SetControl& control) -> Result {
                remember_control(control); // made on the phone: replay it after a reconnect too
                return std::nullopt;
            },
            [](const auto&) -> Result {
                return std::nullopt; // messages meant for the phone are ignored
            },
        },
        message);
}

void Session::update_stats(uint64_t now_us) {
    const uint64_t elapsed = now_us - window_start_us_;
    if (elapsed < 1'000'000) {
        return;
    }
    const double seconds = static_cast<double>(elapsed) / 1e6;
    stats_.fps = static_cast<double>(window_frames_) / seconds;
    stats_.bitrate_kbps = static_cast<double>(window_bytes_) * 8.0 / 1000.0 / seconds;
    window_start_us_ = now_us;
    window_frames_ = 0;
    window_bytes_ = 0;
    observer_.on_stats(stats_);
}

std::string_view to_string(SessionState state) {
    switch (state) {
    case SessionState::Idle: return "idle";
    case SessionState::Connecting: return "connecting";
    case SessionState::Ready: return "ready";
    case SessionState::Streaming: return "streaming";
    case SessionState::Reconnecting: return "reconnecting";
    case SessionState::Failed: return "failed";
    }
    return "unknown";
}

} // namespace framebird
