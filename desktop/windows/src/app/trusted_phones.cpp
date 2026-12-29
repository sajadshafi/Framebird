#include "app/trusted_phones.h"

#include "platform/strings.h"

#include <windows.h>

#include <algorithm>
#include <stdexcept>

namespace framebird::app {

namespace {

constexpr wchar_t kKey[] = L"Software\\BirdsCode\\Framebird\\Phones";

std::wstring value_name(const pairing::Fingerprint& phone) {
    return win::to_wide(pairing::to_hex(phone));
}

} // namespace

bool TrustedPhones::contains(const pairing::Fingerprint& phone) const {
    std::scoped_lock lock(mutex_);
    return RegGetValueW(HKEY_CURRENT_USER, kKey, value_name(phone).c_str(), RRF_RT_REG_SZ, nullptr, nullptr,
                        nullptr) == ERROR_SUCCESS;
}

std::vector<TrustedPhone> TrustedPhones::list() const {
    std::scoped_lock lock(mutex_);
    std::vector<TrustedPhone> phones;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return phones;
    }
    for (DWORD index = 0;; ++index) {
        wchar_t name[128] = {};
        DWORD name_size = static_cast<DWORD>(std::size(name));
        if (RegEnumValueW(key, index, name, &name_size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        wchar_t label[256] = {};
        DWORD label_size = sizeof(label);
        const auto bytes = pairing::from_hex(win::to_utf8(name));
        TrustedPhone phone;
        if (bytes.size() != phone.fingerprint.size() ||
            RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, label, &label_size) != ERROR_SUCCESS) {
            continue;
        }
        std::ranges::copy(bytes, phone.fingerprint.begin());
        phone.name = win::to_utf8(label);
        phones.push_back(std::move(phone));
    }
    RegCloseKey(key);
    return phones;
}

void TrustedPhones::add(const pairing::Fingerprint& phone, const std::string& name) {
    std::scoped_lock lock(mutex_);
    const std::wstring label = win::to_wide(name);
    if (RegSetKeyValueW(HKEY_CURRENT_USER, kKey, value_name(phone).c_str(), REG_SZ, label.c_str(),
                        static_cast<DWORD>((label.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) {
        throw std::runtime_error("could not save the paired phone");
    }
}

void TrustedPhones::remove(const pairing::Fingerprint& phone) {
    std::scoped_lock lock(mutex_);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kKey, value_name(phone).c_str());
}

} // namespace framebird::app
