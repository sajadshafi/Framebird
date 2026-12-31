#pragma once

#include <framebird/net/adb.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <thread>

namespace framebird::app {

// Lets Android phones on a USB cable reach this computer's receiver. Android has no public
// way to talk over the cable except its debugging bridge, so the phone needs "USB debugging".
// Uses the adb server that is running, or starts the adb.exe that comes with Framebird.
class CableLink {
public:
    // Whether a plugged-in phone is waiting for its user to allow this computer. Runs on
    // a background thread, when it changes.
    using Callback = std::function<void(bool waiting_for_permission)>;

    // `include_all` also shares the port with emulators, for development.
    CableLink(Callback callback, bool include_all);
    ~CableLink();

    // Shares the receiver's port with every phone that is plugged in, now or later.
    void start(uint16_t receiver_port);
    void stop();

private:
    void run(std::stop_token stop, uint16_t receiver_port);
    void update(uint16_t receiver_port);
    bool start_server(std::stop_token stop);

    Callback callback_;
    bool include_all_;
    adb::Client client_;
    std::set<std::string> failed_; // phones the last attempt failed for, to log it once
    bool waiting_ = false;
    bool started_server_ = false;
    std::jthread thread_;
};

} // namespace framebird::app
