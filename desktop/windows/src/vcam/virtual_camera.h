#pragma once

#include <windows.h>

#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace framebird::vcam {

enum class CameraStatus {
    Unsupported,  // needs Windows 11
    NotInstalled, // the media source isn't registered yet
    Starting,
    Available, // listed in other apps under its name
    Failed,
};

// Whether FramebirdCamera.dll is registered with Windows, and current.
enum class InstallState { Missing, Outdated, Installed, NotBundled };

// Owns the "Framebird Camera" device (MFCreateVirtualCamera). The camera lives
// as long as Framebird runs and disappears when it exits. Creating and removing
// it can block, so it happens on a worker thread.
class VirtualCamera {
public:
    // Called on the worker thread.
    using StatusCallback = std::function<void(CameraStatus status, std::string detail)>;

    explicit VirtualCamera(StatusCallback callback);
    ~VirtualCamera(); // removes the camera

    VirtualCamera(const VirtualCamera&) = delete;
    VirtualCamera& operator=(const VirtualCamera&) = delete;

    // Publishes the camera under `name`, replacing an earlier one (that's how a rename works).
    void publish(std::wstring name);

    // Windows 11 (build 22000) and later.
    [[nodiscard]] static bool supported();
    [[nodiscard]] static InstallState install_state();

    // Asks for elevation once and registers the media source machine-wide.
    // Blocks while the elevated helper runs. Returns false if it failed or was declined.
    static bool install(HWND owner);

    // Entry points of the elevated helper (`Framebird.exe --install-camera`).
    static int run_install();
    static int run_uninstall();

private:
    void run(std::stop_token stop);

    StatusCallback callback_;
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::optional<std::wstring> pending_name_;
    std::jthread worker_;
};

} // namespace framebird::vcam
