// The virtual camera API is Windows 11 only. Target it in this file alone, and
// load MFCreateVirtualCamera at run time, so Framebird still starts on Windows 10.
#define NTDDI_VERSION 0x0A00000C // NTDDI_WIN10_NI

#include "vcam/virtual_camera.h"

#include "vcam/shared_frames.h"

#include <framebird/util/log.hpp>

#include <aclapi.h>
#include <knownfolders.h>
#include <mfvirtualcamera.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <vector>

namespace framebird::vcam {

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {

using CreateVirtualCameraFn = HRESULT(STDAPICALLTYPE*)(MFVirtualCameraType, MFVirtualCameraLifetime,
                                                       MFVirtualCameraAccess, LPCWSTR, LPCWSTR, const GUID*, ULONG,
                                                       IMFVirtualCamera**);

constexpr DWORD kHelperTimeoutMs = 60'000;

CreateVirtualCameraFn create_function() {
    static const auto function = [] {
        HMODULE module = LoadLibraryExW(L"mfsensorgroup.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return module ? reinterpret_cast<CreateVirtualCameraFn>(GetProcAddress(module, "MFCreateVirtualCamera"))
                      : nullptr;
    }();
    return function;
}

// The device has system lifetime, so it outlives this process and survives renames
// made while Framebird was closed. Remember which name it was registered under, so
// the old device can be removed instead of lingering in every app's camera list.
constexpr wchar_t kStateKey[] = L"Software\\BirdsCode\\Framebird\\VirtualCamera";
constexpr wchar_t kRegisteredName[] = L"RegisteredName";

std::wstring registered_name() {
    wchar_t name[256] = {};
    DWORD size = sizeof(name);
    return RegGetValueW(HKEY_CURRENT_USER, kStateKey, kRegisteredName, RRF_RT_REG_SZ, nullptr, name, &size) ==
                   ERROR_SUCCESS
               ? std::wstring(name)
               : std::wstring();
}

void remember_registered_name(const std::wstring& name) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kStateKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS) {
        return;
    }
    if (name.empty()) {
        RegDeleteValueW(key, kRegisteredName);
    } else {
        RegSetValueExW(key, kRegisteredName, 0, REG_SZ, reinterpret_cast<const BYTE*>(name.c_str()),
                       static_cast<DWORD>((name.size() + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(key);
}

// Removes the system-lifetime device registered under `name`, if there is one.
void remove_device(CreateVirtualCameraFn create, const std::wstring& name) {
    ComPtr<IMFVirtualCamera> camera;
    if (SUCCEEDED(create(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_System,
                         MFVirtualCameraAccess_CurrentUser, name.c_str(), kMediaSourceClsidString, nullptr, 0,
                         &camera))) {
        camera->Remove();
    }
}

fs::path executable_path() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

fs::path bundled_dll() {
    return executable_path().parent_path() / kMediaSourceDllName;
}

// Frame Server runs as Local Service and must be able to read the DLL, which
// rules out per-user folders and the MSIX install folder: install a copy here.
fs::path installed_dll() {
    PWSTR program_data = nullptr;
    fs::path path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &program_data))) {
        path = fs::path(program_data) / L"Framebird" / kMediaSourceDllName;
    }
    CoTaskMemFree(program_data);
    return path;
}

std::wstring server_key() {
    return std::wstring(L"Software\\Classes\\CLSID\\") + kMediaSourceClsidString + L"\\InprocServer32";
}

fs::path registered_dll() {
    wchar_t path[MAX_PATH] = {};
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, server_key().c_str(), nullptr, RRF_RT_REG_SZ, nullptr, path, &size) !=
        ERROR_SUCCESS) {
        return {};
    }
    return path;
}

bool same_contents(const fs::path& a, const fs::path& b) {
    std::error_code error;
    if (fs::equivalent(a, b, error)) {
        return true;
    }
    if (fs::file_size(a, error) != fs::file_size(b, error) || error) {
        return false;
    }
    std::ifstream first(a, std::ios::binary);
    std::ifstream second(b, std::ios::binary);
    return std::equal(std::istreambuf_iterator<char>(first), {}, std::istreambuf_iterator<char>(second));
}

// A service loads the DLL from this folder, so only administrators may change
// it: take ownership (someone may have created the folder first) and replace
// the inherited ProgramData ACL, which lets any user add files.
bool lock_down(const fs::path& folder) {
    constexpr wchar_t kFolderSddl[] = L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)"
                                      L"(A;OICI;0x1200a9;;;AU)(A;OICI;0x1200a9;;;LS)";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kFolderSddl, SDDL_REVISION_1, &descriptor, nullptr)) {
        return false;
    }
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL dacl = nullptr;
    PSID owner = nullptr;
    GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted);
    GetSecurityDescriptorOwner(descriptor, &owner, &defaulted);
    const DWORD status = SetNamedSecurityInfoW(
        const_cast<LPWSTR>(folder.c_str()), SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, owner, nullptr,
        dacl, nullptr);
    LocalFree(descriptor);
    return status == ERROR_SUCCESS;
}

bool register_server(const fs::path& dll) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, server_key().c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }
    const std::wstring path = dll.wstring();
    constexpr wchar_t kThreading[] = L"Both";
    const bool ok =
        RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(path.c_str()),
                       static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS &&
        RegSetValueExW(key, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(kThreading),
                       sizeof(kThreading)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

// Moves a file that may be loaded by Frame Server out of the way, and deletes it at the next restart.
bool retire(const fs::path& file) {
    std::error_code error;
    if (!fs::exists(file, error)) {
        return true;
    }
    if (DeleteFileW(file.c_str())) {
        return true;
    }
    const fs::path aside = file.wstring() + std::format(L".{}.old", GetTickCount64());
    if (!MoveFileExW(file.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return false;
    }
    MoveFileExW(aside.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return true;
}

std::string describe(HRESULT hr) {
    if (hr == E_ACCESSDENIED) {
        return "Windows blocked camera access. Turn on Settings › Privacy & security › Camera › "
               "Let desktop apps access your camera.";
    }
    if (hr == REGDB_E_CLASSNOTREG) {
        return "The Framebird camera component isn't set up. Choose Set up camera from the ⋯ menu.";
    }
    return std::format("Windows couldn't add the camera (error 0x{:08X}).", static_cast<unsigned long>(hr));
}

} // namespace

VirtualCamera::VirtualCamera(StatusCallback callback)
    : callback_(std::move(callback)), worker_([this](std::stop_token stop) { run(stop); }) {}

VirtualCamera::~VirtualCamera() = default; // the worker releases the camera as it stops; it stays registered

void VirtualCamera::publish(std::wstring name) {
    {
        std::scoped_lock lock(mutex_);
        pending_name_ = std::move(name);
    }
    wake_.notify_one();
}

void VirtualCamera::run(std::stop_token stop) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IMFVirtualCamera> camera;
    std::wstring published_name;
    const auto remove = [&] {
        if (camera) {
            camera->Remove();
            camera.Reset();
            remember_registered_name({});
        }
    };

    for (;;) {
        std::wstring name;
        {
            std::unique_lock lock(mutex_);
            if (!wake_.wait(lock, stop, [this] { return pending_name_.has_value(); })) {
                break; // stop requested
            }
            name = std::move(*pending_name_);
            pending_name_.reset();
        }

        if (camera && name == published_name) {
            callback_(CameraStatus::Available, {});
            continue;
        }
        remove(); // renamed: the device under the old name goes away
        const CreateVirtualCameraFn create = create_function();
        if (!create) {
            callback_(CameraStatus::Unsupported, {});
            continue;
        }
        callback_(CameraStatus::Starting, {});

        // A device left under another name, e.g. renamed while Framebird was closed.
        if (const std::wstring stale = registered_name(); !stale.empty() && stale != name) {
            remove_device(create, stale);
            remember_registered_name({});
        }

        // System lifetime: the device stays registered when Framebird exits or restarts (apps then
        // get the idle picture), so apps that have it open never lose it. Creating it again with the
        // same name reopens the existing device rather than adding another.
        HRESULT hr = create(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_System,
                            MFVirtualCameraAccess_CurrentUser, name.c_str(), kMediaSourceClsidString, nullptr, 0,
                            &camera);
        if (SUCCEEDED(hr)) {
            hr = camera->Start(nullptr);
        }
        if (FAILED(hr)) {
            log_warning("could not publish the virtual camera (hr=0x{:08X})", static_cast<unsigned long>(hr));
            remove();
            callback_(CameraStatus::Failed, describe(hr));
        } else {
            log_info("virtual camera published");
            published_name = name;
            remember_registered_name(name);
            callback_(CameraStatus::Available, {});
        }
    }

    if (camera) {
        camera->Shutdown(); // releases our handle; the device stays
        camera.Reset();
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
}

bool VirtualCamera::supported() {
    return create_function() != nullptr;
}

InstallState VirtualCamera::install_state() {
    std::error_code error;
    const fs::path bundled = bundled_dll();
    if (!fs::exists(bundled, error)) {
        return InstallState::NotBundled;
    }
    const fs::path registered = registered_dll();
    if (registered.empty()) {
        return InstallState::Missing;
    }
    return fs::exists(registered, error) && same_contents(registered, bundled) ? InstallState::Installed
                                                                               : InstallState::Outdated;
}

bool VirtualCamera::install(HWND owner) {
    const std::wstring exe = executable_path().wstring();
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.hwnd = owner;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = L"--install-camera";
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) {
        return false; // declined at the elevation prompt
    }
    WaitForSingleObject(info.hProcess, kHelperTimeoutMs);
    DWORD exit_code = 1;
    GetExitCodeProcess(info.hProcess, &exit_code);
    CloseHandle(info.hProcess);
    return exit_code == 0 && install_state() == InstallState::Installed;
}

int VirtualCamera::run_install() {
    std::error_code error;
    const fs::path bundled = bundled_dll();
    const fs::path target = installed_dll();
    if (!fs::exists(bundled, error) || target.empty()) {
        return 2;
    }
    fs::create_directories(target.parent_path(), error);
    if (!lock_down(target.parent_path())) {
        return 5;
    }
    if (!same_contents(bundled, target)) {
        if (!retire(target) || !CopyFileW(bundled.c_str(), target.c_str(), FALSE)) {
            return 3;
        }
    }
    return register_server(target) ? 0 : 4;
}

int VirtualCamera::run_uninstall(const std::wstring& camera_name) {
    // The device outlives the app (system lifetime), so remove it explicitly: the one we
    // recorded, and the current name in case the record is missing.
    if (const CreateVirtualCameraFn create = create_function()) {
        const std::wstring recorded = registered_name();
        if (!recorded.empty()) {
            remove_device(create, recorded);
        }
        if (camera_name != recorded) {
            remove_device(create, camera_name);
        }
        remember_registered_name({});
    }
    RegDeleteTreeW(HKEY_LOCAL_MACHINE,
                   (std::wstring(L"Software\\Classes\\CLSID\\") + kMediaSourceClsidString).c_str());
    const fs::path target = installed_dll();
    return target.empty() || retire(target) ? 0 : 3;
}

} // namespace framebird::vcam
