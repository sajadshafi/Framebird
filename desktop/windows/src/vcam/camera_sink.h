#pragma once

#include "video/decoded_frame.h"

#include <windows.h>

#include <cstdint>

namespace framebird::vcam {

// Publishes decoded frames to the "Framebird Camera" media source through the
// shared section (see shared_frames.h). The source creates the section when an
// app opens the camera, so until then frames are simply dropped here.
// Runs on the session worker thread.
class CameraSink : public video::FrameSink {
public:
    CameraSink() = default;
    ~CameraSink() override;

    CameraSink(const CameraSink&) = delete;
    CameraSink& operator=(const CameraSink&) = delete;

    void on_frame(const video::DecodedFrame& frame) override;
    void on_stream_reset() override;

private:
    bool open_section();

    HANDLE section_ = nullptr;
    void* view_ = nullptr;
    uint64_t next_open_attempt_ms_ = 0;
};

} // namespace framebird::vcam
