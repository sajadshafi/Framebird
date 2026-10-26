#include "test.hpp"

#include "framebird/protocol/channel.hpp"
#include "framebird/session/session.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace framebird;
using namespace framebird::protocol;
using namespace std::chrono_literals;

namespace {

// Records observer events and lets the test wait for conditions.
class RecordingObserver : public SessionObserver {
public:
    void on_state_changed(SessionState state, const std::string&) override {
        std::scoped_lock lock(mutex_);
        states_.push_back(state);
        changed_.notify_all();
    }
    void on_device_info(const HelloAck& info) override {
        std::scoped_lock lock(mutex_);
        device_name_ = info.device_name;
    }
    void on_video_frame(const VideoFrame&) override {
        std::scoped_lock lock(mutex_);
        ++frames_;
        changed_.notify_all();
    }

    template <typename Predicate>
    bool wait_until(Predicate predicate, std::chrono::milliseconds timeout = 5s) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, timeout, [&] { return predicate(*this); });
    }

    bool saw(SessionState state) const { return std::find(states_.begin(), states_.end(), state) != states_.end(); }
    SessionState last() const { return states_.empty() ? SessionState::Idle : states_.back(); }
    int frames() const { return frames_; }
    std::string device_name() const { return device_name_; }

private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<SessionState> states_;
    std::string device_name_;
    int frames_ = 0;
};

// Plays the phone's side of the protocol for one connection: answers the
// handshake, then sends `frames` video frames once streaming is requested.
void serve_one_connection(net::Listener& listener, int frames) try {
    MessageChannel channel(listener.accept());
    for (;;) {
        auto message = channel.receive(2s);
        if (!message) {
            return;
        }
        if (std::holds_alternative<Hello>(*message)) {
            channel.send(HelloAck{kProtocolVersion, "Test iPhone", "iPhone15,2", {CameraPosition::Back}, {}});
        } else if (std::holds_alternative<StartStream>(*message)) {
            channel.send(StreamFormat{VideoCodec::H264, 1280, 720, 30, {0x67}, {0x68}});
            for (int i = 0; i < frames; ++i) {
                channel.send(VideoFrame{static_cast<uint64_t>(i), i == 0, {0, 0, 0, 1, 0x65}});
            }
            return; // closing the socket simulates a dropped link
        }
    }
} catch (const std::exception&) {
    // The desktop hung up first; nothing left to serve.
}

DeviceEndpoint loopback(uint16_t port) {
    return {"wifi:test", "Test iPhone", Transport::WiFi, "127.0.0.1", port, 0};
}

SessionOptions fast_options() {
    SessionOptions options;
    options.client_name = "tests";
    options.client_id = "test-client";
    options.connect_timeout = 1000ms;
    return options;
}

} // namespace

TEST_CASE("session: handshake, stream, and reconnect replays streaming") {
    net::Listener listener = net::Listener::bind_tcp(0, net::BindScope::Loopback);
    std::thread phone([&] {
        serve_one_connection(listener, 3); // first link drops after 3 frames
        serve_one_connection(listener, 2); // reconnect should resume streaming on its own
    });

    RecordingObserver observer;
    {
        Session session(fast_options(), observer);
        session.connect(loopback(listener.port()));

        CHECK(observer.wait_until([](auto& o) { return o.saw(SessionState::Ready); }));
        CHECK(observer.device_name() == "Test iPhone");

        session.start_stream();
        CHECK(observer.wait_until([](auto& o) { return o.frames() >= 5; }));
        CHECK(observer.saw(SessionState::Reconnecting));
        CHECK(session.wants_streaming());

        phone.join();
        session.disconnect();
        CHECK(session.state() == SessionState::Idle);
    }
}

TEST_CASE("session: sends the video mode and adjustments before starting") {
    net::Listener listener = net::Listener::bind_tcp(0, net::BindScope::Loopback);
    std::vector<MessageType> received;
    SetVideoMode mode;
    std::thread phone([&] {
        try {
            MessageChannel channel(listener.accept());
            for (;;) {
                auto message = channel.receive(2s);
                if (!message) {
                    return;
                }
                received.push_back(type_of(*message));
                if (std::holds_alternative<Hello>(*message)) {
                    HelloAck ack{kProtocolVersion, "Test iPhone", "iPhone15,2", {CameraPosition::Back}, {}};
                    ack.capabilities = {{CameraPosition::Back, {{1920, 1080, 60}}, {}}};
                    channel.send(ack);
                } else if (const auto* set = std::get_if<SetVideoMode>(&*message)) {
                    mode = *set;
                } else if (std::holds_alternative<StartStream>(*message)) {
                    return;
                }
            }
        } catch (const std::exception&) {
        }
    });

    RecordingObserver observer;
    Session session(fast_options(), observer);
    session.set_video({1080, 60, Orientation::Landscape});
    session.set_control(CameraPosition::Back, {CameraControl::Zoom, false, 150});
    session.start_stream();
    session.connect(loopback(listener.port()));
    phone.join();
    session.disconnect();

    // Wi-Fi carries 1080p at 30 fps, so the choice is resolved down before it's sent.
    CHECK(mode.height == 1080 && mode.fps == 30);
    const auto at = [&](MessageType type) { return std::ranges::find(received, type) - received.begin(); };
    CHECK(at(MessageType::SetVideoMode) < at(MessageType::StartStream));
    CHECK(at(MessageType::SetControl) < at(MessageType::StartStream));
    CHECK(at(MessageType::StartStream) < std::ssize(received));
}

TEST_CASE("session: gives up after the retry budget when nothing listens") {
    uint16_t closed_port = 0;
    {
        net::Listener probe = net::Listener::bind_tcp(0, net::BindScope::Loopback);
        closed_port = probe.port();
    }

    RecordingObserver observer;
    SessionOptions options = fast_options();
    options.max_reconnect_attempts = 1;

    Session session(options, observer);
    session.connect(loopback(closed_port));
    CHECK(observer.wait_until([](auto& o) { return o.last() == SessionState::Failed; }, 10s));
}

TEST_CASE("session: a busy phone fails without retrying") {
    net::Listener listener = net::Listener::bind_tcp(0, net::BindScope::Loopback);
    std::thread phone([&] {
        try {
            MessageChannel channel(listener.accept());
            (void)channel.receive(2s);
            channel.send(Error{ErrorCode::Busy, "busy"});
            (void)channel.receive(2s); // hold the socket open until the desktop leaves
        } catch (const std::exception&) {
        }
    });

    RecordingObserver observer;
    Session session(fast_options(), observer);
    session.connect(loopback(listener.port()));
    CHECK(observer.wait_until([](auto& o) { return o.last() == SessionState::Failed; }));
    CHECK(!observer.saw(SessionState::Reconnecting));

    session.disconnect();
    phone.join();
}
