#pragma once

#include "app/trusted_phones.h"
#include "platform/mdns_advertiser.h"
#include "platform/tls_server.h"

#include <framebird/session/receiver.hpp>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace framebird::app {

// Lets Android phones find this computer and connect to it: the core Receiver with
// Windows' TLS, mDNS advertising, the pairing dialog and the list of paired phones.
// Any phone on the network may connect unless the user wants to be asked first.
class PhoneReceiver final : public ReceiverDelegate {
public:
    struct Callbacks {
        // Both run on receiver threads.
        std::function<bool(const std::string& endpoint_id)> can_accept;
        std::function<void(const DeviceEndpoint&)> on_attached;
    };

    PhoneReceiver(std::string computer_name, Callbacks callbacks);
    ~PhoneReceiver() override;

    // Returns an explanation if it can't start, otherwise an empty string.
    std::string start();
    void stop();
    [[nodiscard]] bool running() const { return advertiser_ != nullptr; }
    // Where a phone can reach this computer by hand, e.g. "192.168.1.20:47391".
    [[nodiscard]] std::string address() const;

    [[nodiscard]] uint16_t port() const { return receiver_.port(); }
    void set_confirms_new_phones(bool confirms) { confirms_new_phones_ = confirms; }

    [[nodiscard]] TrustedPhones& phones() { return phones_; }
    Connector connector() { return receiver_.connector(); }

private:
    SecureLink secure(net::Socket socket, std::stop_token stop) override;
    pairing::Fingerprint identity() override;
    bool confirms_new_phones() override { return confirms_new_phones_; }
    bool is_trusted(const pairing::Fingerprint& phone) override;
    void trust(const pairing::Fingerprint& phone, const std::string& name) override;
    bool can_accept(const std::string& endpoint_id) override;
    std::unique_ptr<PairingPrompt> ask_to_pair(const std::string& phone_name, const std::string& code) override;
    void on_attached(const DeviceEndpoint& endpoint) override;

    std::string computer_name_;
    Callbacks callbacks_;
    TrustedPhones phones_;
    std::atomic<bool> confirms_new_phones_{false};
    std::unique_ptr<win::TlsServer> tls_;
    std::unique_ptr<win::MdnsAdvertiser> advertiser_;
    Receiver receiver_; // last: its threads stop before what they use goes away
};

} // namespace framebird::app
