#pragma once

#include "platform/mdns_browser.h"

#include <framebird/session/session.hpp>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace framebird::app {

// Merges the two ways of finding a phone, USB (usbmuxd) and Wi-Fi (Bonjour),
// into one list ordered USB first, since USB is the more stable link.
class DeviceDirectory {
public:
    // Called from a background thread with the full list whenever it changes.
    using Callback = std::function<void(std::vector<DeviceEndpoint>)>;

    explicit DeviceDirectory(Callback callback);
    ~DeviceDirectory();

    void start();

    // False when Apple's USB service isn't installed; the UI explains how to get it.
    [[nodiscard]] bool usb_available() const { return usb_available_; }

private:
    void poll_usb(std::stop_token stop);
    void on_wifi_services(std::vector<win::MdnsService> services);
    void publish();

    Callback callback_;
    win::MdnsBrowser browser_;

    std::mutex mutex_;
    std::vector<DeviceEndpoint> usb_;
    std::vector<DeviceEndpoint> wifi_;
    std::vector<DeviceEndpoint> published_;
    std::atomic<bool> usb_available_{true};

    std::jthread usb_thread_;
};

} // namespace framebird::app
