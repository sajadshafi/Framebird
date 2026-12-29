#pragma once

#include <windows.h>
#include <windns.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace framebird::win {

// Publishes a DNS-SD service on the local network for as long as it lives.
class MdnsAdvertiser {
public:
    using TxtRecords = std::vector<std::pair<std::wstring, std::wstring>>;

    MdnsAdvertiser(const std::wstring& instance_name, const std::wstring& service_type, uint16_t port,
                   const TxtRecords& txt = {});
    ~MdnsAdvertiser();

    MdnsAdvertiser(const MdnsAdvertiser&) = delete;
    MdnsAdvertiser& operator=(const MdnsAdvertiser&) = delete;

    [[nodiscard]] bool registered() const { return registered_; }

private:
    PDNS_SERVICE_INSTANCE instance_ = nullptr;
    DNS_SERVICE_REGISTER_REQUEST request_{};
    bool registered_ = false;
};

} // namespace framebird::win
