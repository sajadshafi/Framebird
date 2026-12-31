#pragma once

#include "framebird/net/stream.hpp"
#include "framebird/protocol/messages.hpp"
#include "framebird/session/pairing.hpp"
#include "framebird/session/session.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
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

// An encrypted connection whose peer has proven who it is.
struct SecureLink {
    std::unique_ptr<net::Stream> stream;
    pairing::Fingerprint peer{};
};

// Asks the computer's user to compare codes. Destroying it closes the question.
class PairingPrompt {
public:
    virtual ~PairingPrompt() = default;
    // Nothing until the user answers.
    virtual std::optional<bool> answer() = 0;
};

// What the platform app provides to a Receiver. Methods run on the receiver's
// threads and may be called concurrently.
class ReceiverDelegate {
public:
    virtual ~ReceiverDelegate() = default;

    // Encrypts and authenticates a new connection (TLS on every platform app).
    // Throws if the peer fails; must return promptly once `stop` is requested.
    virtual SecureLink secure(net::Socket socket, std::stop_token stop) = 0;
    // The certificate fingerprint phones see for this computer.
    virtual pairing::Fingerprint identity() = 0;

    // Whether to ask this computer's user before a phone they haven't paired connects.
    virtual bool confirms_new_phones() = 0;
    virtual bool is_trusted(const pairing::Fingerprint& phone) = 0;
    virtual void trust(const pairing::Fingerprint& phone, const std::string& name) = 0;
    // Whether this phone may take the session now; false while another one streams.
    virtual bool can_accept(const std::string& endpoint_id) = 0;
    virtual std::unique_ptr<PairingPrompt> ask_to_pair(const std::string& phone_name, const std::string& code) = 0;

    // A phone has been let in and waits for a session on `endpoint`.
    virtual void on_attached(const DeviceEndpoint& endpoint) = 0;
};

struct ReceiverOptions {
    std::string computer_name;
    std::chrono::milliseconds message_timeout{5000};  // each step of the attach handshake
    std::chrono::milliseconds pairing_timeout{90000}; // for both users to compare codes
    std::chrono::milliseconds pairing_cooldown{5000}; // between pairing attempts, after one fails
};

// Accepts phones that connect to the desktop, the reverse of the iPhone's
// topology: authenticates them, runs pairing if the user wants to be asked, and keeps their
// connection until a Session picks it up through `connector`. From there on both
// topologies are the same protocol. See docs/protocol.md, "Receiver connections".
class Receiver {
public:
    Receiver(ReceiverOptions options, ReceiverDelegate& delegate);
    ~Receiver();

    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;

    // Listens on `port`, or on a free one if it's taken. Throws NetError.
    void start(uint16_t port, net::BindScope scope = net::BindScope::AllInterfaces);
    void stop();
    [[nodiscard]] uint16_t port() const { return port_; }

    // Opens inbound endpoints by waiting for the phone to dial in (again), and
    // everything else with `fallback`.
    Connector connector(Connector fallback = default_connector());

private:
    struct Connection {
        std::jthread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };

    void accept_loop(std::stop_token stop);
    void serve(std::stop_token stop, net::Socket socket);
    // Returns whether the phone is trusted now.
    bool pair(std::stop_token stop, protocol::MessageChannel& channel, const protocol::Attach& attach,
              const pairing::Fingerprint& peer);
    bool begin_pairing();
    void end_pairing(bool succeeded);
    void reap_connections();
    std::unique_ptr<net::Stream> take(const DeviceEndpoint& endpoint, std::chrono::milliseconds timeout);

    ReceiverOptions options_;
    ReceiverDelegate& delegate_;
    net::Listener listener_;
    uint16_t port_ = 0;

    std::mutex mutex_;
    std::condition_variable arrived_;
    std::map<std::string, std::unique_ptr<net::Stream>> waiting_; // by endpoint id
    uint32_t next_link_ = 1;
    bool pairing_ = false;
    std::chrono::steady_clock::time_point pairing_allowed_{};

    std::vector<Connection> connections_; // accept thread only
    std::jthread accept_thread_;
};

// "phone:<fingerprint>", the endpoint id of a phone that dials in.
std::string inbound_endpoint_id(const pairing::Fingerprint& phone);

} // namespace framebird
