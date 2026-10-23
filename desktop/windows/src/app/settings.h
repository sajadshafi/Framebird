#pragma once

#include <string>

namespace framebird::app {

// Per-user preferences, kept in HKCU\Software\BirdsCode\Framebird.
struct Settings {
    std::wstring camera_name;          // empty: the default name
    bool camera_setup_declined = false; // don't offer the one-time setup on launch again

    static Settings load();
    void save() const;
};

} // namespace framebird::app
