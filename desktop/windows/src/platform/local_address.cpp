#include "platform/local_address.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <vector>

namespace framebird::win {

std::string local_ipv4_address() {
    constexpr ULONG kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER |
                             GAA_FLAG_INCLUDE_GATEWAYS;
    ULONG size = 32 * 1024;
    std::vector<unsigned char> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET, kFlags, nullptr,
                                      reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != ERROR_SUCCESS) {
        return {};
    }

    // The adapter with a gateway and the lowest metric is the one Windows prefers. Virtual
    // switches (Hyper-V, WSL) have no gateway.
    const IP_ADAPTER_ADDRESSES* best = nullptr;
    for (const auto* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter;
         adapter = adapter->Next) {
        if (adapter->OperStatus == IfOperStatusUp && adapter->FirstGatewayAddress && adapter->FirstUnicastAddress &&
            (!best || adapter->Ipv4Metric < best->Ipv4Metric)) {
            best = adapter;
        }
    }
    if (!best) {
        return {};
    }
    char text[INET_ADDRSTRLEN] = {};
    const auto* address = reinterpret_cast<const sockaddr_in*>(best->FirstUnicastAddress->Address.lpSockaddr);
    inet_ntop(AF_INET, &address->sin_addr, text, sizeof(text));
    return text;
}

} // namespace framebird::win
