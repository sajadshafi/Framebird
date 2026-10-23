#pragma once

#include "video/decoded_frame.h"
#include "video/frame_store.h"

#include <atomic>
#include <functional>

namespace framebird::video {

// Converts decoded frames to BGRA for the on-screen preview and signals the UI.
class PreviewSink : public FrameSink {
public:
    PreviewSink(FrameStore& store, std::function<void()> on_frame_ready)
        : store_(store), on_frame_ready_(std::move(on_frame_ready)) {}

    void on_frame(const DecodedFrame& frame) override;
    void on_stream_reset() override;

    // While the window is minimized nobody sees the preview: skip the BGRA
    // conversion so the decode thread only feeds the virtual camera. Any thread.
    void set_visible(bool visible) { visible_ = visible; }

private:
    FrameStore& store_;
    std::function<void()> on_frame_ready_;
    std::atomic<bool> visible_{true};
};

} // namespace framebird::video
