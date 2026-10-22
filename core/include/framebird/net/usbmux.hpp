#pragma once

#include "framebird/net/socket.hpp"

#include <cstdint>
#include <string>
#include <vector>

// Client for Apple's usbmuxd, the system service that multiplexes TCP
// connections to iOS devices over USB. It ships with Apple Devices / iTunes on
// Windows (TCP 127.0.0.1:27015) and with macOS (/var/run/usbmuxd).
namespace framebird::usbmux {

struct UsbDevice {
    uint32_t device_id = 0;
    std::string serial_number;
};

// True when the usbmuxd service is reachable on this machine.
[[nodiscard]] bool service_available();

// iOS devices currently attached over USB. Throws net::NetError if usbmuxd is unreachable.
[[nodiscard]] std::vector<UsbDevice> list_devices();

// Opens a tunnel to TCP `port` on the device. The returned socket carries the
// raw byte stream of that connection.
[[nodiscard]] net::Socket connect(uint32_t device_id, uint16_t port);

} // namespace framebird::usbmux
