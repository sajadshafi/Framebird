#pragma once

#include <objbase.h>

namespace framebird::win {

// Joins the calling thread to the multithreaded COM apartment for the life of
// the thread. Call before using Media Foundation on a thread COM hasn't seen.
inline void ensure_com_on_this_thread() {
    struct Apartment {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() {
            if (SUCCEEDED(hr)) {
                CoUninitialize();
            }
        }
    };
    thread_local Apartment apartment;
    (void)apartment;
}

} // namespace framebird::win
