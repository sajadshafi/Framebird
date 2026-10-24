#pragma once

#include <windows.h>

#include <cstdint>
#include <vector>

namespace framebird::vcam {

// Reads the newest picture Framebird.exe published in the shared section and
// renders it into an NV12 output of any size, letterboxed to keep the aspect.
// Without a recent picture (the app is closed or not streaming) it renders an
// idle picture instead, so apps always get frames.
class FrameReader {
public:
    FrameReader() = default;
    ~FrameReader();

    FrameReader(const FrameReader&) = delete;
    FrameReader& operator=(const FrameReader&) = delete;

    // `y` and `uv` are the output planes, both `pitch` bytes per row.
    void render(uint8_t* y, uint8_t* uv, size_t pitch, uint32_t width, uint32_t height);

private:
    bool open_section();
    void render_idle(uint8_t* y, uint8_t* uv, size_t pitch, uint32_t width, uint32_t height);

    HANDLE section_ = nullptr;
    void* view_ = nullptr;
    uint64_t next_open_attempt_ms_ = 0;

    std::vector<uint8_t> idle_; // cached idle picture, packed NV12
    uint32_t idle_width_ = 0;
    uint32_t idle_height_ = 0;
};

} // namespace framebird::vcam
