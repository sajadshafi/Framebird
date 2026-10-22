#pragma once

#include <windows.h>
#include <windns.h>

#include <cstdint>
#include <string>

namespace framebird::sim {

// Publishes a DNS-SD service on the local network, as the iPhone does with Bonjour.
class MdnsAdvertiser {
public:
    MdnsAdvertiser(const std::wstring& instance_name, const std::wstring& service_type, uint16_t port);
    ~MdnsAdvertiser();

    MdnsAdvertiser(const MdnsAdvertiser&) = delete;
    MdnsAdvertiser& operator=(const MdnsAdvertiser&) = delete;

    [[nodiscard]] bool registered() const { return registered_; }

private:
    PDNS_SERVICE_INSTANCE instance_ = nullptr;
    DNS_SERVICE_REGISTER_REQUEST request_{};
    bool registered_ = false;
};

} // namespace framebird::sim
