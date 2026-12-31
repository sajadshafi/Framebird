#include "app/settings.h"

#include <windows.h>

namespace framebird::app {

namespace {

constexpr wchar_t kKey[] = L"Software\\BirdsCode\\Framebird";
constexpr wchar_t kCameraName[] = L"CameraName";
constexpr wchar_t kCameraSetupDeclined[] = L"CameraSetupDeclined";
constexpr wchar_t kVideoHeight[] = L"VideoHeight";
constexpr wchar_t kVideoFps[] = L"VideoFps";
constexpr wchar_t kOrientation[] = L"Orientation";
constexpr wchar_t kAcceptPhones[] = L"AcceptPhones";
constexpr wchar_t kConfirmNewPhones[] = L"ConfirmNewPhones";

uint32_t load_dword(const wchar_t* name, uint32_t fallback) {
    DWORD value = 0;
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS
               ? value
               : fallback;
}

void save_dword(HKEY key, const wchar_t* name, uint32_t value) {
    const DWORD data = value;
    RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&data), sizeof(data));
}

} // namespace

Settings Settings::load() {
    Settings settings;

    wchar_t name[256] = {};
    DWORD size = sizeof(name);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, kCameraName, RRF_RT_REG_SZ, nullptr, name, &size) == ERROR_SUCCESS) {
        settings.camera_name = name;
    }

    settings.camera_setup_declined = load_dword(kCameraSetupDeclined, 0) != 0;
    settings.video_height = load_dword(kVideoHeight, 0);
    settings.video_fps = load_dword(kVideoFps, 0);
    settings.orientation = load_dword(kOrientation, 0);
    settings.accept_phones = load_dword(kAcceptPhones, 1) != 0;
    settings.confirm_new_phones = load_dword(kConfirmNewPhones, 0) != 0;
    return settings;
}

void Settings::save() const {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    RegSetValueExW(key, kCameraName, 0, REG_SZ, reinterpret_cast<const BYTE*>(camera_name.c_str()),
                   static_cast<DWORD>((camera_name.size() + 1) * sizeof(wchar_t)));
    save_dword(key, kCameraSetupDeclined, camera_setup_declined ? 1 : 0);
    save_dword(key, kVideoHeight, video_height);
    save_dword(key, kVideoFps, video_fps);
    save_dword(key, kOrientation, orientation);
    save_dword(key, kAcceptPhones, accept_phones ? 1 : 0);
    save_dword(key, kConfirmNewPhones, confirm_new_phones ? 1 : 0);
    RegCloseKey(key);
}

} // namespace framebird::app
