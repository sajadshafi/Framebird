#include "app/device_directory.h"

#include "platform/strings.h"

#include <framebird/net/usbmux.hpp>
#include <framebird/protocol/packet.hpp>
#include <framebird/util/log.hpp>

#include <chrono>
#include <condition_variable>

namespace framebird::app {

using namespace std::chrono_literals;

namespace {

constexpr auto kUsbPollInterval = 2s;

} // namespace

DeviceDirectory::DeviceDirectory(Callback callback)
    : callback_(std::move(callback)),
      browser_(win::to_wide(protocol::kBonjourServiceType),
               [this](std::vector<win::MdnsService> services) { on_wifi_services(std::move(services)); }) {}

DeviceDirectory::~DeviceDirectory() {
    usb_thread_.request_stop();
}

void DeviceDirectory::start() {
    browser_.start();
    usb_thread_ = std::jthread([this](std::stop_token stop) { poll_usb(stop); });
}

void DeviceDirectory::poll_usb(std::stop_token stop) {
    std::mutex sleep_mutex;
    std::condition_variable_any sleeper;

    while (!stop.stop_requested()) {
        std::vector<DeviceEndpoint> found;
        try {
            for (const auto& device : usbmux::list_devices()) {
                DeviceEndpoint endpoint;
                endpoint.id = "usb:" + device.serial_number;
                endpoint.name = "Phone"; // until it says what it's called
                endpoint.transport = Transport::Usb;
                endpoint.usb_device_id = device.device_id;
                found.push_back(std::move(endpoint));
            }
            usb_available_ = true;
        } catch (const std::exception&) {
            usb_available_ = false; // Apple Mobile Device Service isn't running
        }

        {
            std::scoped_lock lock(mutex_);
            usb_ = std::move(found);
        }
        publish();

        std::unique_lock lock(sleep_mutex);
        sleeper.wait_for(lock, stop, kUsbPollInterval, [] { return false; });
    }
}

void DeviceDirectory::on_wifi_services(std::vector<win::MdnsService> services) {
    std::vector<DeviceEndpoint> found;
    for (auto& service : services) {
        DeviceEndpoint endpoint;
        endpoint.id = "wifi:" + service.instance;
        endpoint.name = std::move(service.name);
        endpoint.transport = Transport::WiFi;
        endpoint.host = std::move(service.host);
        endpoint.port = service.port;
        found.push_back(std::move(endpoint));
    }
    {
        std::scoped_lock lock(mutex_);
        wifi_ = std::move(found);
    }
    publish();
}

void DeviceDirectory::publish() {
    std::vector<DeviceEndpoint> merged;
    {
        std::scoped_lock lock(mutex_);
        merged = usb_;
        merged.insert(merged.end(), wifi_.begin(), wifi_.end());
        if (merged == published_) {
            return;
        }
        published_ = merged;
    }
    log_info("devices: {} found", merged.size());
    callback_(std::move(merged));
}

} // namespace framebird::app
