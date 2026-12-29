#include "app/phone_receiver.h"

#include "platform/local_address.h"
#include "platform/strings.h"
#include "ui/pairing_dialog.h"

#include <framebird/protocol/packet.hpp>
#include <framebird/util/log.hpp>

#include <format>
#include <span>

namespace framebird::app {

namespace {

// Enough of the fingerprint to recognise a paired computer in a list. Trust is
// always checked against the whole one, inside TLS.
constexpr size_t kAdvertisedIdBytes = 16;

ReceiverOptions receiver_options(const std::string& computer_name) {
    ReceiverOptions options;
    options.computer_name = computer_name;
    return options;
}

} // namespace

PhoneReceiver::PhoneReceiver(std::string computer_name, Callbacks callbacks)
    : computer_name_(std::move(computer_name)), callbacks_(std::move(callbacks)),
      receiver_(receiver_options(computer_name_), *this) {}

PhoneReceiver::~PhoneReceiver() {
    stop();
}

std::string PhoneReceiver::start() {
    if (running()) {
        return {};
    }
    try {
        if (!tls_) {
            tls_ = std::make_unique<win::TlsServer>();
        }
        receiver_.start(protocol::kReceiverPort);
    } catch (const std::exception& error) {
        log_error("receiver: {}", error.what());
        return std::format("Android phones can't connect: {}", error.what());
    }

    const auto id = pairing::to_hex(std::span(tls_->fingerprint()).first(kAdvertisedIdBytes));
    const win::MdnsAdvertiser::TxtRecords txt{
        {L"txtvers", L"1"},
        {L"pv", std::to_wstring(protocol::kProtocolVersion)},
        {L"id", win::to_wide(id)},
        {L"os", L"windows"},
    };
    advertiser_ = std::make_unique<win::MdnsAdvertiser>(
        win::to_wide(computer_name_), win::to_wide(protocol::kReceiverServiceType), receiver_.port(), txt);
    return {};
}

void PhoneReceiver::stop() {
    advertiser_.reset();
    receiver_.stop();
}

std::string PhoneReceiver::address() const {
    const std::string host = win::local_ipv4_address();
    return running() && !host.empty() ? std::format("{}:{}", host, receiver_.port()) : std::string();
}

SecureLink PhoneReceiver::secure(net::Socket socket, std::stop_token stop) {
    return tls_->accept(std::move(socket), stop);
}

pairing::Fingerprint PhoneReceiver::identity() {
    return tls_->fingerprint();
}

bool PhoneReceiver::is_trusted(const pairing::Fingerprint& phone) {
    return phones_.contains(phone);
}

void PhoneReceiver::trust(const pairing::Fingerprint& phone, const std::string& name) {
    phones_.add(phone, name);
}

bool PhoneReceiver::can_accept(const std::string& endpoint_id) {
    return callbacks_.can_accept(endpoint_id);
}

std::unique_ptr<PairingPrompt> PhoneReceiver::ask_to_pair(const std::string& phone_name, const std::string& code) {
    return ui::show_pairing_dialog(phone_name, code);
}

void PhoneReceiver::on_attached(const DeviceEndpoint& endpoint) {
    callbacks_.on_attached(endpoint);
}

} // namespace framebird::app
