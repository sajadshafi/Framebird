#pragma once

#include "video/decoded_frame.h"
#include "video/h264_decoder.h"

#include <framebird/protocol/messages.hpp>

#include <vector>

namespace framebird::video {

// Decodes the incoming stream once and fans each picture out to every sink.
// Runs on the session worker thread.
class VideoPipeline {
public:
    void add_sink(FrameSink& sink) { sinks_.push_back(&sink); }

    void on_stream_format(const protocol::StreamFormat& format);

    // Returns false when the decoder needs a keyframe; the caller should ask the phone for one.
    bool on_video_frame(const protocol::VideoFrame& frame);

    // Drops decoder state, e.g. when the connection ends.
    void reset();

private:
    H264Decoder decoder_;
    std::vector<FrameSink*> sinks_;
};

} // namespace framebird::video
