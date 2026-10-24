#pragma once

#include <windows.h>

#include <atomic>

#define FB_RETURN_IF_FAILED(expression)                                                                                \
    do {                                                                                                               \
        const HRESULT fb_hr_ = (expression);                                                                           \
        if (FAILED(fb_hr_)) {                                                                                          \
            return fb_hr_;                                                                                             \
        }                                                                                                              \
    } while (0)

namespace framebird::vcam {

// Live COM objects and server locks, for DllCanUnloadNow.
inline std::atomic<long> g_module_references{0};

// Counts a COM object against the module for its lifetime.
struct ModuleReference {
    ModuleReference() { ++g_module_references; }
    ~ModuleReference() { --g_module_references; }
    ModuleReference(const ModuleReference&) = delete;
    ModuleReference& operator=(const ModuleReference&) = delete;
};

// IKsControl results for property sets the camera doesn't implement.
inline constexpr HRESULT kKsNotFound = HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);

} // namespace framebird::vcam
