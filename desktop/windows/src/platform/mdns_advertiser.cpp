#include "platform/mdns_advertiser.h"

#include "platform/strings.h"

#include <framebird/util/log.hpp>

#include <format>

namespace framebird::win {
namespace {

VOID WINAPI on_registered(DWORD status, PVOID, PDNS_SERVICE_INSTANCE instance) {
    if (status == ERROR_SUCCESS) {
        log_info("mDNS: advertising {}", instance ? to_utf8(instance->pszInstanceName) : "service");
    } else {
        log_warning("mDNS: registration failed (status {})", status);
    }
    if (instance) {
        DnsServiceFreeInstance(instance);
    }
}

std::wstring local_host_name() {
    wchar_t buffer[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    GetComputerNameW(buffer, &size);
    return std::wstring(buffer) + L".local";
}

} // namespace

MdnsAdvertiser::MdnsAdvertiser(const std::wstring& instance_name, const std::wstring& service_type, uint16_t port,
                               const TxtRecords& txt) {
    const std::wstring full_name = std::format(L"{}.{}.local", instance_name, service_type);
    const std::wstring host = local_host_name();

    std::vector<PCWSTR> keys;
    std::vector<PCWSTR> values;
    for (const auto& [key, value] : txt) {
        keys.push_back(key.c_str());
        values.push_back(value.c_str());
    }
    instance_ = DnsServiceConstructInstance(full_name.c_str(), host.c_str(), nullptr, nullptr, port, 0, 0,
                                            static_cast<DWORD>(keys.size()), keys.data(), values.data());
    if (!instance_) {
        log_warning("mDNS: could not build the service record");
        return;
    }

    request_.Version = DNS_QUERY_REQUEST_VERSION1;
    request_.pServiceInstance = instance_;
    request_.pRegisterCompletionCallback = on_registered;
    registered_ = DnsServiceRegister(&request_, nullptr) == DNS_REQUEST_PENDING;
}

MdnsAdvertiser::~MdnsAdvertiser() {
    if (registered_) {
        DnsServiceDeRegister(&request_, nullptr);
    }
    if (instance_) {
        DnsServiceFreeInstance(instance_);
    }
}

} // namespace framebird::win
