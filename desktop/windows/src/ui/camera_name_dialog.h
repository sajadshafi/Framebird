#pragma once

#include <windows.h>

#include <optional>
#include <string>

namespace framebird::ui {

// Modal "Rename camera" dialog. Returns the entered name (possibly empty, which
// means the default), or nothing when cancelled.
std::optional<std::wstring> ask_camera_name(HWND owner, const std::wstring& current, const std::wstring& fallback);

} // namespace framebird::ui
