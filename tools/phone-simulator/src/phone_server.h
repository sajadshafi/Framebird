#pragma once

#include <framebird/net/socket.hpp>
#include <framebird/protocol/channel.hpp>
#include <framebird/protocol/messages.hpp>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace framebird::sim {

struct PhoneOptions {
    std::string device_name = "Framebird Simulator";
    uint16_t port = protocol::kDefaultPort;
};

// Serves one desktop at a time, exactly like the iPhone app: answers the
// handshake, streams while asked to, and honours camera, video mode, camera
// control and keyframe requests.
class PhoneServer {
public:
    explicit PhoneServer(PhoneOptions options);

    // Accepts and serves connections until the process exits.
    [[noreturn]] void run();

private:
    struct StreamSettings {
        bool streaming = false;
        protocol::CameraPosition camera = protocol::CameraPosition::Back;
        protocol::QualityPreset quality = protocol::QualityPreset::Auto;
        std::optional<protocol::SetVideoMode> mode; // replaces `quality` once the desktop sends one
        uint64_t generation = 0; // bumped whenever the encoder must be rebuilt
        // Adjustments per camera, as the desktop set them.
        std::vector<protocol::SetControl> controls;
    };

    void serve(net::Socket socket);
    void stream_loop(std::stop_token stop, protocol::MessageChannel& channel);
    void update(const std::function<void(StreamSettings&)>& change);
    StreamSettings settings() const;
    // The active camera's adjustments, with made-up readings for automatic ones.
    protocol::CameraState camera_state() const;

    PhoneOptions options_;
    net::Listener listener_;

    mutable std::mutex mutex_;
    StreamSettings settings_;
    std::atomic<bool> keyframe_requested_{false};
};

} // namespace framebird::sim
