#include "test.hpp"

#include "framebird/protocol/channel.hpp"
#include "framebird/session/receiver.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <set>

using namespace framebird;
using namespace framebird::protocol;
using namespace std::chrono_literals;

namespace {

pairing::Fingerprint filled(uint8_t value) {
    pairing::Fingerprint fingerprint{};
    fingerprint.fill(value);
    return fingerprint;
}

const pairing::Fingerprint kDesktop = filled(0x11);
const pairing::Fingerprint kPhone = filled(0x22);

// Stands in for the platform app: no encryption, and every peer is kPhone.
class FakeDelegate : public ReceiverDelegate {
public:
    std::set<pairing::Fingerprint> trusted;
    bool accepting = true;
    bool confirms = true;
    std::optional<bool> user_answer = true;
    std::string shown_name;
    std::string shown_code;

    SecureLink secure(net::Socket socket, std::stop_token) override {
        return {std::make_unique<net::SocketStream>(std::move(socket)), kPhone};
    }
    pairing::Fingerprint identity() override { return kDesktop; }
    bool confirms_new_phones() override { return confirms; }
    bool is_trusted(const pairing::Fingerprint& phone) override { return trusted.contains(phone); }
    void trust(const pairing::Fingerprint& phone, const std::string&) override { trusted.insert(phone); }
    bool can_accept(const std::string&) override { return accepting; }
    std::unique_ptr<PairingPrompt> ask_to_pair(const std::string& name, const std::string& code) override {
        shown_name = name;
        shown_code = code;
        struct Prompt : PairingPrompt {
            explicit Prompt(std::optional<bool> a) : value(a) {}
            std::optional<bool> answer() override { return value; }
            std::optional<bool> value;
        };
        return std::make_unique<Prompt>(user_answer);
    }
    void on_attached(const DeviceEndpoint& endpoint) override {
        std::scoped_lock lock(mutex_);
        attached_.push_back(endpoint);
        changed_.notify_all();
    }

    DeviceEndpoint wait_attached(size_t count) {
        std::unique_lock lock(mutex_);
        CHECK(changed_.wait_for(lock, 5s, [&] { return attached_.size() >= count; }));
        return attached_[count - 1];
    }
    size_t attached_count() {
        std::scoped_lock lock(mutex_);
        return attached_.size();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<DeviceEndpoint> attached_;
};

ReceiverOptions options() {
    ReceiverOptions options;
    options.computer_name = "Test PC";
    options.message_timeout = 1000ms;
    options.pairing_timeout = 2000ms;
    options.pairing_cooldown = 0ms;
    return options;
}

std::unique_ptr<MessageChannel> dial(uint16_t port) {
    return std::make_unique<MessageChannel>(net::Socket::connect_tcp("127.0.0.1", port, 1000ms));
}

Attach attach_message(bool pair = false, std::vector<uint8_t> commitment = {}) {
    return {kProtocolVersion, "android", "Test Pixel", "Pixel 8", "0.3.0", pair, std::move(commitment)};
}

template <typename T>
T receive(MessageChannel& channel) {
    const auto message = channel.receive(3s);
    CHECK(message.has_value());
    CHECK(std::holds_alternative<T>(*message));
    return std::get<T>(*message);
}

// Answers a session's handshake and sends `frames` once streaming starts.
void play_phone(MessageChannel& channel, int frames) {
    receive<Hello>(channel);
    HelloAck ack{kProtocolVersion, "Test Pixel", "Pixel 8", {CameraPosition::Back}, {}};
    ack.capabilities = {{CameraPosition::Back, {{1280, 720, 30}}, {}}};
    channel.send(ack);
    for (;;) {
        const auto message = channel.receive(3s);
        CHECK(message.has_value());
        if (std::holds_alternative<StartStream>(*message)) {
            break;
        }
    }
    channel.send(StreamFormat{VideoCodec::H264, 1280, 720, 30, {0x67}, {0x68}});
    for (int i = 0; i < frames; ++i) {
        channel.send(VideoFrame{static_cast<uint64_t>(i), i == 0, {0, 0, 0, 1, 0x65}});
    }
}

class CountingObserver : public SessionObserver {
public:
    void on_video_frame(const VideoFrame&) override { bump([&] { ++frames; }); }
    void on_phone_request(const PhoneRequest& request) override { bump([&] { requests.push_back(request); }); }
    void on_state_changed(SessionState state, const std::string& text) override {
        bump([&] {
            states.push_back(state);
            detail = text;
        });
    }

    template <typename Predicate>
    bool wait(Predicate predicate) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, 6s, predicate);
    }

    int frames = 0;
    std::vector<PhoneRequest> requests;
    std::vector<SessionState> states;
    std::string detail;

private:
    template <typename F>
    void bump(F change) {
        std::scoped_lock lock(mutex_);
        change();
        changed_.notify_all();
    }
    std::mutex mutex_;
    std::condition_variable changed_;
};

} // namespace

TEST_CASE("receiver: an unknown phone is told to pair") {
    FakeDelegate delegate;
    Receiver receiver(options(), delegate);
    receiver.start(0, net::BindScope::Loopback);

    const auto phone = dial(receiver.port());
    phone->send(attach_message());
    CHECK(receive<AttachReply>(*phone).status == AttachStatus::NotPaired);
    CHECK(delegate.attached_count() == 0);
}

TEST_CASE("receiver: an unknown phone is let in when the user needn't be asked") {
    FakeDelegate delegate;
    delegate.confirms = false;
    Receiver receiver(options(), delegate);
    receiver.start(0, net::BindScope::Loopback);

    const auto phone = dial(receiver.port());
    phone->send(attach_message());
    const AttachReply reply = receive<AttachReply>(*phone);
    CHECK(reply.status == AttachStatus::Accepted);
    CHECK(reply.computer_name == "Test PC");
    CHECK(delegate.wait_attached(1).transport == Transport::Usb); // it came from this computer
    CHECK(delegate.trusted.empty());                              // asking again later starts from scratch
    CHECK(delegate.shown_code.empty());
}

TEST_CASE("receiver: pairing shows both sides the same code and then attaches") {
    FakeDelegate delegate;
    Receiver receiver(options(), delegate);
    receiver.start(0, net::BindScope::Loopback);

    const auto nonce = crypto::random_bytes(kPairingHashSize);
    const auto phone = dial(receiver.port());
    phone->send(attach_message(true, pairing::commitment(nonce)));
    const AttachReply reply = receive<AttachReply>(*phone);
    CHECK(reply.status == AttachStatus::Pairing);
    CHECK(reply.computer_name == "Test PC");
    phone->send(PairReveal{nonce});
    phone->send(PairConfirm{true});
    CHECK(receive<AttachReply>(*phone).status == AttachStatus::Accepted);

    CHECK(delegate.shown_code == pairing::code(kDesktop, kPhone, reply.nonce, nonce));
    CHECK(delegate.shown_name == "Test Pixel");
    CHECK(delegate.trusted.contains(kPhone));
    CHECK(delegate.wait_attached(1).id == inbound_endpoint_id(kPhone));
}

TEST_CASE("receiver: pairing is refused when either user says no or the nonce changes") {
    const auto attempt = [](std::optional<bool> computer, bool phone_agrees, bool honest) {
        FakeDelegate delegate;
        delegate.user_answer = computer;
        Receiver receiver(options(), delegate);
        receiver.start(0, net::BindScope::Loopback);

        const auto nonce = crypto::random_bytes(kPairingHashSize);
        const auto phone = dial(receiver.port());
        phone->send(attach_message(true, pairing::commitment(nonce)));
        CHECK(receive<AttachReply>(*phone).status == AttachStatus::Pairing);
        phone->send(PairReveal{honest ? nonce : crypto::random_bytes(kPairingHashSize)});
        try {
            phone->send(PairConfirm{phone_agrees});
        } catch (const net::NetError&) { // the desktop may already have hung up
        }
        CHECK(receive<AttachReply>(*phone).status == AttachStatus::Declined);
        CHECK(delegate.trusted.empty());
        CHECK(delegate.attached_count() == 0);
        CHECK(honest || delegate.shown_code.empty()); // a cheater never gets a prompt
    };
    attempt(false, true, true);
    attempt(true, false, true);
    attempt(true, true, false);
    attempt(std::nullopt, true, true); // nobody at the computer: times out
}

TEST_CASE("receiver: busy, wrong version and stray messages") {
    FakeDelegate delegate;
    delegate.trusted.insert(kPhone);
    delegate.accepting = false;
    Receiver receiver(options(), delegate);
    receiver.start(0, net::BindScope::Loopback);

    auto phone = dial(receiver.port());
    phone->send(attach_message());
    CHECK(receive<AttachReply>(*phone).status == AttachStatus::Busy);

    phone = dial(receiver.port());
    Attach future = attach_message();
    future.protocol_version = 2;
    phone->send(future);
    CHECK(receive<AttachReply>(*phone).status == AttachStatus::UnsupportedVersion);

    // Anything but Attach first, or an oversize packet, just closes the connection.
    phone = dial(receiver.port());
    phone->send(StartStream{});
    CHECK_THROWS(phone->receive(3s));
    phone = dial(receiver.port());
    phone->send(VideoFrame{0, true, std::vector<uint8_t>(100'000)});
    CHECK_THROWS(phone->receive(3s));
    CHECK(delegate.attached_count() == 0);
}

TEST_CASE("receiver: a session streams from an attached phone and survives a redial") {
    FakeDelegate delegate;
    delegate.trusted.insert(kPhone);
    Receiver receiver(options(), delegate);
    receiver.start(0, net::BindScope::Loopback);

    CountingObserver observer;
    SessionOptions session_options;
    session_options.client_name = "tests";
    Session session(session_options, observer, receiver.connector());

    auto phone = dial(receiver.port());
    phone->send(attach_message());
    CHECK(receive<AttachReply>(*phone).status == AttachStatus::Accepted);
    const DeviceEndpoint first = delegate.wait_attached(1);
    CHECK(first.inbound());
    session.start_stream();
    session.connect(first);
    play_phone(*phone, 3);
    CHECK(observer.wait([&] { return observer.frames >= 3; }));

    // The phone's own Stop button.
    PhoneRequest stop;
    stop.streaming = false;
    phone->send(stop);
    CHECK(observer.wait([&] { return observer.requests.size() == 1; }));
    CHECK(observer.requests[0].streaming == false);
    CHECK(!observer.requests[0].camera && !observer.requests[0].video);

    // The link drops; the phone dials again and streaming resumes by itself.
    phone.reset();
    phone = dial(receiver.port());
    phone->send(attach_message());
    CHECK(receive<AttachReply>(*phone).status == AttachStatus::Accepted);
    CHECK(delegate.wait_attached(2).inbound_link != first.inbound_link);
    play_phone(*phone, 2);
    CHECK(observer.wait([&] { return observer.frames >= 5; }));

    // Leaving on purpose ends the session instead of waiting for the phone.
    phone->send(Bye{"Disconnected on the phone"});
    CHECK(observer.wait([&] { return observer.states.back() == SessionState::Failed; }));
    CHECK(observer.detail == "Disconnected on the phone");
    session.disconnect();
}

TEST_CASE("receiver: names from the network are safe to show") {
    FakeDelegate delegate;
    delegate.trusted.insert(kPhone);
    Receiver receiver(options(), delegate);
    receiver.start(0, net::BindScope::Loopback);

    const auto phone = dial(receiver.port());
    Attach attach = attach_message();
    attach.device_name = "Line\nbreak " + std::string(200, 'x');
    phone->send(attach);
    const std::string name = delegate.wait_attached(1).name;
    CHECK(name.size() == 64);
    CHECK(name.starts_with("Linebreak"));
}
