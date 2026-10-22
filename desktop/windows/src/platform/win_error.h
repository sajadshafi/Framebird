#pragma once

#include <windows.h>

#include <format>
#include <stdexcept>
#include <string_view>

namespace framebird::win {

class HResultError : public std::runtime_error {
public:
    HResultError(HRESULT hr, std::string_view what)
        : std::runtime_error(std::format("{} (hr=0x{:08X})", what, static_cast<unsigned long>(hr))), hr_(hr) {}

    [[nodiscard]] HRESULT code() const { return hr_; }

private:
    HRESULT hr_;
};

inline void check(HRESULT hr, std::string_view what) {
    if (FAILED(hr)) {
        throw HResultError(hr, what);
    }
}

} // namespace framebird::win
