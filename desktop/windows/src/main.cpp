#include "app/application.h"
#include "platform/strings.h"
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
        result = vcam::VirtualCamera::run_uninstall();
    }
    LocalFree(argv);
    return result;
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
    PlatformScope platform;
    app::Application application(parse_command_line());
    return application.run(instance, show_command);
}
