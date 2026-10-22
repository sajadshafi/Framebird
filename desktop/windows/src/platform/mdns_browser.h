#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace framebird::win {

struct MdnsService {
    std::string instance; // full instance name, unique on the network
    std::string name;     // user-facing part, e.g. "Test iPhone"
    std::string host;     // numeric address
    uint16_t port = 0;
};

// Continuously browses for a DNS-SD service type using the Windows 10+ DNS
// service APIs. The callback receives the complete current list on an OS
// thread-pool thread whenever it changes.
class MdnsBrowser {
public:
    using Callback = std::function<void(std::vector<MdnsService>)>;

    MdnsBrowser(std::wstring service_type, Callback callback);
    ~MdnsBrowser();

    MdnsBrowser(const MdnsBrowser&) = delete;
    MdnsBrowser& operator=(const MdnsBrowser&) = delete;

    // Returns false if browsing is unavailable on this system.
    bool start();

    struct State; // shared with OS callbacks; defined in the .cpp

private:
    std::shared_ptr<State> state_;
};

} // namespace framebird::win
