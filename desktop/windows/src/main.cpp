#include "app/application.h"
#include "platform/strings.h"
#include "app/settings.h"
#include "vcam/shared_frames.h"
#include "vcam/virtual_camera.h"

#include <framebird/protocol/packet.hpp>
#include <framebird/util/log.hpp>

#include <mfapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <windows.h>

#include <charconv>
#include <optional>
#include <string>
#include <string_view>

using namespace framebird;

namespace {

// Parses "host:port" (or just "host", using the default port).
std::optional<DeviceEndpoint> parse_endpoint(const std::string& text) {
    DeviceEndpoint endpoint;
    endpoint.transport = Transport::WiFi;
    endpoint.port = protocol::kDefaultPort;
    endpoint.host = text;

    if (const auto colon = text.rfind(':'); colon != std::string::npos && text.find(':') == colon) {
        endpoint.host = text.substr(0, colon);
        const auto [ptr, ec] = std::from_chars(text.data() + colon + 1, text.data() + text.size(), endpoint.port);
        if (ec != std::errc{}) {
            return std::nullopt;
        }
    }
    if (endpoint.host.empty()) {
        return std::nullopt;
    }
    endpoint.id = "manual:" + text;
    endpoint.name = endpoint.host;
    return endpoint;
}

app::LaunchOptions parse_command_line() {
    app::LaunchOptions options;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--connect" && i + 1 < argc) {
            options.manual_endpoint = parse_endpoint(win::to_utf8(argv[++i]));
        } else if (arg == L"--cable-to-emulators") {
            options.cable_to_emulators = true;
        } else if (arg == L"--verbose") {
            set_min_log_level(LogLevel::Debug);
        }
    }
    LocalFree(argv);
    return options;
}

// `--install-camera` / `--uninstall-camera`: the elevated helper that registers
// the virtual camera's media source. Returns its exit code, or nothing for a normal launch.
std::optional<int> run_helper_command() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::optional<int> result;
    if (argc == 2 && std::wstring_view(argv[1]) == L"--install-camera") {
        result = vcam::VirtualCamera::run_install();
    } else if (argc == 2 && std::wstring_view(argv[1]) == L"--uninstall-camera") {
        const app::Settings settings = app::Settings::load();
        result = vcam::VirtualCamera::run_uninstall(settings.camera_name.empty() ? vcam::kDefaultCameraName
                                                                                 : settings.camera_name);
    }
    LocalFree(argv);
    return result;
}

// Two Framebirds would compete for the phone, the port and the camera. Brings the
// one that is running to the front and returns true if there is one.
bool show_running_instance() {
    // Kept until the process ends.
    static const HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\BirdsCode.Framebird");
    if (!mutex || GetLastError() != ERROR_ALREADY_EXISTS) {
        return false;
    }
    if (HWND window = FindWindowW(ui::kMainWindowClass, nullptr)) {
        if (IsIconic(window)) {
            ShowWindow(window, SW_RESTORE);
        }
        SetForegroundWindow(window);
    }
    return true;
}

// Windows 11 throttles apps whose windows are minimized or covered (EcoQoS):
// their threads run on efficiency cores at low clocks. Framebird decodes video
// in real time for other apps while it sits in the background, so a throttled
// decoder falls behind, frames pile up in the socket and play back in a burst
// when the window returns. Opt out, as media apps are expected to.
void keep_full_speed_in_background() {
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    state.StateMask = 0; // both off
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
}

// Process-wide COM and Media Foundation lifetime.
class PlatformScope {
public:
    PlatformScope() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        // Keeps the MTA alive while worker threads come and go, so decoder
        // objects created there can be released from any thread.
        CoIncrementMTAUsage(&mta_cookie_);
        MFStartup(MF_VERSION, MFSTARTUP_LITE);
    }
    ~PlatformScope() {
        MFShutdown();
        if (mta_cookie_) {
            CoDecrementMTAUsage(mta_cookie_);
        }
        CoUninitialize();
    }

    PlatformScope(const PlatformScope&) = delete;
    PlatformScope& operator=(const PlatformScope&) = delete;

private:
    CO_MTA_USAGE_COOKIE mta_cookie_ = nullptr;
};

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
    if (const auto exit_code = run_helper_command()) {
        return *exit_code;
    }
    app::LaunchOptions options = parse_command_line();
    if (!options.manual_endpoint && show_running_instance()) {
        return 0;
    }
    keep_full_speed_in_background();
    PlatformScope platform;
    app::Application application(std::move(options));
    return application.run(instance, show_command);
}
