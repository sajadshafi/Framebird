#include "framebird/session/receiver.hpp"

#include "framebird/protocol/channel.hpp"
#include "framebird/util/log.hpp"

#include <algorithm>

namespace framebird {

using namespace std::chrono_literals;
using namespace protocol;

namespace {

constexpr auto kPoll = 200ms;
// How long one connect attempt waits for a phone; the session retries with backoff.
constexpr auto kMaxTakeWait = 500ms;
// Connections still proving who they are. Further ones are dropped at once.
constexpr size_t kMaxUnauthenticated = 4;
// Attach messages are tiny; a stranger doesn't get to make us allocate megabytes.
constexpr uint32_t kMaxAttachPayload = 4096;
constexpr size_t kMaxNameLength = 64;
constexpr auto kRefusalLinger = 1000ms;

std::string shortened(std::string name) {
    // Names go into dialogs: no line breaks or other control characters.
    std::erase_if(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
    if (name.size() > kMaxNameLength) {
        size_t end = kMaxNameLength;
        while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xC0) == 0x80) {
            --end; // don't cut a UTF-8 character in half
        }
        name.resize(end);
    }
    return name.empty() ? "Android phone" : name;
}

// Waits for a `T`. Any other message, or none in time, ends the handshake.
template <typename T>
T expect(MessageChannel& channel, std::stop_token stop, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
        if (auto message = channel.receive(kPoll)) {
            if (auto* expected = std::get_if<T>(&*message)) {
                return std::move(*expected);
            }
            throw net::NetError("unexpected message during attach");
        }
    }
    throw net::NetError("the phone didn't answer in time");
}

} // namespace

std::string inbound_endpoint_id(const pairing::Fingerprint& phone) {
    return "phone:" + pairing::to_hex(phone);
}

Receiver::Receiver(ReceiverOptions options, ReceiverDelegate& delegate)
    : options_(std::move(options)), delegate_(delegate) {}

Receiver::~Receiver() {
    stop();
}

void Receiver::start(uint16_t port, net::BindScope scope) {
    stop();
    try {
        listener_ = net::Listener::bind_tcp(port, scope);
    } catch (const net::NetError& error) {
        if (port == 0) {
            throw;
        }
        log_warning("receiver: {}; using a free port", error.what());
        listener_ = net::Listener::bind_tcp(0, scope);
    }
    port_ = listener_.port();
    log_info("receiver: listening on port {}", port_);
    accept_thread_ = std::jthread([this](std::stop_token stop) { accept_loop(stop); });
}

void Receiver::stop() {
    if (accept_thread_.joinable()) {
        accept_thread_.request_stop();
        accept_thread_.join();
    }
    for (auto& connection : connections_) {
        connection.thread.request_stop();
    }
    connections_.clear(); // joins
    listener_.close();
    port_ = 0;
    std::scoped_lock lock(mutex_);
    waiting_.clear();
}

void Receiver::accept_loop(std::stop_token stop) {
    while (!stop.stop_requested()) {
        try {
            const bool ready = listener_.wait_acceptable(kPoll);
            reap_connections();
            if (!ready) {
                continue;
            }
            net::Socket socket = listener_.accept();
            if (connections_.size() >= kMaxUnauthenticated) {
                continue; // closes the socket
            }
            auto done = std::make_shared<std::atomic<bool>>(false);
            connections_.push_back(
                {std::jthread([this, done, socket = std::move(socket)](std::stop_token connection_stop) mutable {
                     serve(connection_stop, std::move(socket));
                     *done = true;
                 }),
                 done});
        } catch (const std::exception& error) {
            log_warning("receiver: accept failed: {}", error.what());
            std::this_thread::sleep_for(kPoll);
        }
    }
}

void Receiver::reap_connections() {
    std::erase_if(connections_, [](const Connection& connection) { return connection.done->load(); });
}

void Receiver::serve(std::stop_token stop, net::Socket socket) try {
    const bool on_cable = socket.peer_is_local();
    SecureLink link = delegate_.secure(std::move(socket), stop);
    MessageChannel channel(std::move(link.stream));
    channel.set_max_payload(kMaxAttachPayload);

    Attach attach = expect<Attach>(channel, stop, options_.message_timeout);
    attach.device_name = shortened(std::move(attach.device_name));
    const auto refuse = [&](AttachStatus status) {
        channel.send(AttachReply{status, options_.computer_name, {}});
        // Let the phone hang up first: closing with its data unread would reset the
        // connection, and the reply could be lost with it.
        const auto deadline = std::chrono::steady_clock::now() + kRefusalLinger;
        while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
            (void)channel.receive(kPoll); // throws once the phone is gone
        }
    };

    if (attach.protocol_version != kProtocolVersion) {
        refuse(AttachStatus::UnsupportedVersion);
        return;
    }
    if (attach.pair) {
        if (attach.commitment.size() != kPairingHashSize) {
            refuse(AttachStatus::Declined);
            return;
        }
        if (!begin_pairing()) {
            refuse(AttachStatus::Busy);
            return;
        }
        bool paired = false;
        try {
            paired = pair(stop, channel, attach, link.peer);
        } catch (...) {
            end_pairing(false);
            throw;
        }
        end_pairing(paired);
        if (!paired) {
            refuse(AttachStatus::Declined);
            return;
        }
    } else if (delegate_.confirms_new_phones() && !delegate_.is_trusted(link.peer)) {
        refuse(AttachStatus::NotPaired);
        return;
    }

    DeviceEndpoint endpoint;
    endpoint.id = inbound_endpoint_id(link.peer);
    endpoint.name = attach.device_name;
    endpoint.transport = on_cable ? Transport::Usb : Transport::WiFi;
    if (!delegate_.can_accept(endpoint.id)) {
        refuse(AttachStatus::Busy);
        return;
    }

    channel.send(AttachReply{AttachStatus::Accepted, options_.computer_name, {}});
    log_info("receiver: {} ({}, {}) attached", attach.device_name, attach.device_model, attach.platform);
    {
        std::scoped_lock lock(mutex_);
        endpoint.inbound_link = next_link_++;
        waiting_[endpoint.id] = channel.release(); // a phone that dials again replaces its old link
    }
    arrived_.notify_all();
    delegate_.on_attached(endpoint);
} catch (const std::exception& error) {
    log_info("receiver: connection dropped: {}", error.what());
}

bool Receiver::pair(std::stop_token stop, MessageChannel& channel, const Attach& attach,
                    const pairing::Fingerprint& peer) {
    const std::vector<uint8_t> nonce = crypto::random_bytes(kPairingHashSize);
    channel.send(AttachReply{AttachStatus::Pairing, options_.computer_name, nonce});

    const PairReveal reveal = expect<PairReveal>(channel, stop, options_.message_timeout);
    if (reveal.nonce.size() != kPairingHashSize || pairing::commitment(reveal.nonce) != attach.commitment) {
        log_warning("receiver: pairing refused, the phone changed its nonce");
        return false;
    }

    const std::string code = pairing::code(delegate_.identity(), peer, nonce, reveal.nonce);
    const auto prompt = delegate_.ask_to_pair(attach.device_name, code);

    // Both users have to agree, in either order.
    bool phone_agreed = false;
    const auto deadline = std::chrono::steady_clock::now() + options_.pairing_timeout;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
        const std::optional<bool> answer = prompt->answer();
        if (answer && !*answer) {
            return false;
        }
        if (answer && phone_agreed) {
            delegate_.trust(peer, attach.device_name);
            log_info("receiver: paired with {}", attach.device_name);
            return true;
        }
        if (const auto message = channel.receive(kPoll)) { // throws once the phone hangs up
            const auto* confirm = std::get_if<PairConfirm>(&*message);
            if (!confirm || !confirm->matches) {
                return false;
            }
            phone_agreed = true;
        }
    }
    return false;
}

bool Receiver::begin_pairing() {
    std::scoped_lock lock(mutex_);
    if (pairing_ || std::chrono::steady_clock::now() < pairing_allowed_) {
        return false;
    }
    pairing_ = true;
    return true;
}

void Receiver::end_pairing(bool succeeded) {
    std::scoped_lock lock(mutex_);
    pairing_ = false;
    if (!succeeded) {
        pairing_allowed_ = std::chrono::steady_clock::now() + options_.pairing_cooldown;
    }
}

std::unique_ptr<net::Stream> Receiver::take(const DeviceEndpoint& endpoint, std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    const auto here = [&] { return waiting_.contains(endpoint.id); };
    if (!arrived_.wait_for(lock, std::min<std::chrono::milliseconds>(timeout, kMaxTakeWait), here)) {
        throw net::NetError("waiting for the phone to connect again");
    }
    return std::move(waiting_.extract(endpoint.id).mapped());
}

Connector Receiver::connector(Connector fallback) {
    return [this, fallback = std::move(fallback)](const DeviceEndpoint& endpoint, std::chrono::milliseconds timeout) {
        return endpoint.inbound() ? take(endpoint, timeout) : fallback(endpoint, timeout);
    };
}

} // namespace framebird
