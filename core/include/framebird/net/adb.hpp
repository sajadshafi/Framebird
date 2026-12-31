#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Talks to a running adb server, Android's bridge to phones on a USB cable. Enough to
// see which phones are plugged in and to let them reach a port on this computer.
namespace framebird::adb {

inline constexpr uint16_t kServerPort = 5037;

struct Device {
    std::string serial;
    std::string state; // "device" once usable, "unauthorized" until the user allows this computer

    [[nodiscard]] bool ready() const { return state == "device"; }
    [[nodiscard]] bool awaiting_permission() const { return state == "unauthorized" || state == "authorizing"; }
    // Emulators and phones debugged over Wi-Fi are listed too.
    [[nodiscard]] bool on_cable() const;

    bool operator==(const Device&) const = default;
};

// Parses the server's device list: one "<serial>\t<state>" per line.
std::vector<Device> parse_devices(std::string_view list);

class Client {
public:
    explicit Client(uint16_t server_port = kServerPort) : port_(server_port) {}

    // All of these throw net::NetError if the server isn't running or refuses.
    [[nodiscard]] std::vector<Device> devices() const;
    // Makes `port` on the phone's own loopback address lead to `port` on this computer's.
    // Cheap to repeat; it only acts when the phone doesn't have the route yet.
    void share_port(const std::string& serial, uint16_t phone_port, uint16_t computer_port) const;
    void stop_server() const;

private:
    uint16_t port_;
};

} // namespace framebird::adb
