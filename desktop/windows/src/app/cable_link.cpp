#include "app/cable_link.h"

#include <framebird/protocol/packet.hpp>
#include <framebird/util/log.hpp>

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>

namespace framebird::app {

using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

constexpr auto kPollInterval = 2s;
constexpr auto kRetryServer = 30s; // after adb couldn't be started
constexpr DWORD kStartTimeoutMs = 15'000;
constexpr DWORD kStartPollMs = 100;

fs::path environment(const wchar_t* name) {
    wchar_t value[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(name, value, MAX_PATH);
    return length > 0 && length < MAX_PATH ? fs::path(value) : fs::path();
}

// The copy next to Framebird.exe, or a developer's Android SDK.
fs::path find_adb() {
    wchar_t exe[32768] = {};
    GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::error_code error;
    const fs::path bundled = fs::path(exe).parent_path() / L"adb" / L"adb.exe";
    if (fs::exists(bundled, error)) {
        return bundled;
    }
    const fs::path sdk = environment(L"ANDROID_HOME");
    const fs::path installed = sdk / L"platform-tools" / L"adb.exe";
    return !sdk.empty() && fs::exists(installed, error) ? installed : fs::path();
}

} // namespace

CableLink::CableLink(Callback callback, bool include_all)
    : callback_(std::move(callback)), include_all_(include_all) {}

CableLink::~CableLink() {
    stop();
}

void CableLink::start(uint16_t receiver_port) {
    stop();
    thread_ = std::jthread([this, receiver_port](std::stop_token stop) { run(stop, receiver_port); });
}

void CableLink::stop() {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
    if (started_server_) {
        started_server_ = false;
        try {
            client_.stop_server(); // or it would keep files of ours open, e.g. during an update
        } catch (const std::exception&) { // already gone
        }
    }
    if (std::exchange(waiting_, false)) {
        callback_(false);
    }
}

void CableLink::run(std::stop_token stop, uint16_t receiver_port) {
    std::mutex mutex;
    std::condition_variable_any sleeper;
    auto next_server_start = std::chrono::steady_clock::now();
    while (!stop.stop_requested()) {
        try {
            update(receiver_port);
        } catch (const std::exception&) { // no server
            if (std::exchange(waiting_, false)) {
                callback_(false);
            }
            if (std::chrono::steady_clock::now() >= next_server_start) {
                next_server_start = std::chrono::steady_clock::now() + kRetryServer;
                if (start_server(stop)) {
                    continue;
                }
            }
        }
        std::unique_lock lock(mutex);
        sleeper.wait_for(lock, stop, kPollInterval, [] { return false; });
    }
}

void CableLink::update(uint16_t receiver_port) {
    bool waiting = false;
    std::set<std::string> failed;
    for (const adb::Device& device : client_.devices()) {
        if (!include_all_ && !device.on_cable()) {
            continue;
        }
        waiting = waiting || device.awaiting_permission();
        if (!device.ready()) {
            continue;
        }
        try {
            // The phone always looks for the default port, whichever one this computer got.
            client_.share_port(device.serial, protocol::kReceiverPort, receiver_port);
        } catch (const std::exception& error) {
            if (!failed_.contains(device.serial)) {
                log_warning("cable: can't share the port with a phone: {}", error.what());
            }
            failed.insert(device.serial);
        }
    }
    failed_ = std::move(failed);
    if (waiting != waiting_) {
        waiting_ = waiting;
        callback_(waiting);
    }
}

bool CableLink::start_server(std::stop_token stop) {
    const fs::path adb = find_adb();
    if (adb.empty()) {
        log_info("cable: adb isn't available, so Android phones connect over Wi-Fi only");
        return false;
    }
    std::wstring command = L"\"" + adb.wstring() + L"\" start-server";
    wchar_t folder[MAX_PATH] = {};
    GetSystemDirectoryW(folder, MAX_PATH); // not ours: the server would keep it in use
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(adb.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder,
                        &startup, &process)) {
        log_warning("cable: could not start adb (error {})", GetLastError());
        return false;
    }
    DWORD exit_code = 1;
    for (DWORD waited = 0; waited < kStartTimeoutMs; waited += kStartPollMs) {
        if (WaitForSingleObject(process.hProcess, kStartPollMs) == WAIT_OBJECT_0) {
            GetExitCodeProcess(process.hProcess, &exit_code);
            break;
        }
        if (stop.stop_requested()) {
            break;
        }
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    started_server_ = exit_code == 0;
    log_info("cable: adb {}", started_server_ ? "started" : "didn't start");
    return started_server_;
}

} // namespace framebird::app
