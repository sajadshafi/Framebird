#pragma once

#include <cstdint>
#include <string>

namespace framebird::app {

// Per-user preferences, kept in HKCU\Software\BirdsCode\Framebird.
struct Settings {
    std::wstring camera_name;          // empty: the default name
    bool camera_setup_declined = false; // don't offer the one-time setup on launch again
    // Resolution, frame rate (0: Auto) and orientation (0: landscape, 1: portrait).
    uint32_t video_height = 0;
    uint32_t video_fps = 0;
    uint32_t orientation = 0;
    bool accept_phones = true;       // let Android phones connect to this computer
    bool confirm_new_phones = false; // ask, and compare codes, before an unknown one connects

    static Settings load();
    void save() const;
};

} // namespace framebird::app
