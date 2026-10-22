#pragma once

#include <cstddef>
#include <cstdint>

namespace framebird::video {

// A borrowed view of one decoded NV12 picture. Valid only during the callback
// that delivers it.
struct DecodedFrame {
    uint32_t width = 0;  // visible size
    uint32_t height = 0;
    const uint8_t* y_plane = nullptr;
    size_t y_stride = 0;
    const uint8_t* uv_plane = nullptr; // interleaved Cb/Cr at half resolution
    size_t uv_stride = 0;
    uint64_t pts_us = 0;
};

// Anything that consumes decoded frames: the preview today, the virtual camera next.
class FrameSink {
public:
    virtual ~FrameSink() = default;
    virtual void on_frame(const DecodedFrame& frame) = 0;
    virtual void on_stream_reset() {}
};

} // namespace framebird::video
