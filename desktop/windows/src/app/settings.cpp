#include "app/settings.h"

#include <windows.h>

namespace framebird::app {

namespace {

constexpr wchar_t kKey[] = L"Software\\BirdsCode\\Framebird";
constexpr wchar_t kCameraName[] = L"CameraName";
constexpr wchar_t kCameraSetupDeclined[] = L"CameraSetupDeclined";

} // namespace

Settings Settings::load() {
    Settings settings;

    wchar_t name[256] = {};
    DWORD size = sizeof(name);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, kCameraName, RRF_RT_REG_SZ, nullptr, name, &size) == ERROR_SUCCESS) {
        settings.camera_name = name;
    }

    DWORD declined = 0;
    size = sizeof(declined);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, kCameraSetupDeclined, RRF_RT_REG_DWORD, nullptr, &declined, &size) ==
        ERROR_SUCCESS) {
        settings.camera_setup_declined = declined != 0;
    }
    return settings;
}

void Settings::save() const {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    RegSetValueExW(key, kCameraName, 0, REG_SZ, reinterpret_cast<const BYTE*>(camera_name.c_str()),
                   static_cast<DWORD>((camera_name.size() + 1) * sizeof(wchar_t)));
    const DWORD declined = camera_setup_declined ? 1 : 0;
    RegSetValueExW(key, kCameraSetupDeclined, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&declined),
                   sizeof(declined));
    RegCloseKey(key);
}

} // namespace framebird::app
