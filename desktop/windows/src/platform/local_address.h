#pragma once

#include <string>

namespace framebird::win {

// This computer's IPv4 address on the network it reaches others through, or an
// empty string when it isn't connected.
std::string local_ipv4_address();

} // namespace framebird::win
