#pragma once

#include "video/decoded_frame.h"
#include "video/frame_store.h"

#include <functional>

namespace framebird::video {

// Converts decoded frames to BGRA for the on-screen preview and signals the UI.
class PreviewSink : public FrameSink {
public:
    PreviewSink(FrameStore& store, std::function<void()> on_frame_ready)
        : store_(store), on_frame_ready_(std::move(on_frame_ready)) {}

    void on_frame(const DecodedFrame& frame) override;
    void on_stream_reset() override;

private:
    FrameStore& store_;
    std::function<void()> on_frame_ready_;
};

} // namespace framebird::video
