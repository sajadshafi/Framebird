#pragma once

#include <chrono>
#include <cstdint>

namespace framebird {

// Monotonic microseconds, used for timestamps and heartbeat round trips.
inline uint64_t monotonic_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

} // namespace framebird
