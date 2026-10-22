#include "video/video_pipeline.h"

#include <framebird/util/log.hpp>

namespace framebird::video {

void VideoPipeline::on_stream_format(const protocol::StreamFormat& format) {
    try {
        decoder_.configure(format);
    } catch (const std::exception& error) {
        log_error("could not start the video decoder: {}", error.what());
        decoder_.reset();
    }
    for (FrameSink* sink : sinks_) {
        sink->on_stream_reset();
    }
}

bool VideoPipeline::on_video_frame(const protocol::VideoFrame& frame) {
    return decoder_.decode(frame, [this](const DecodedFrame& picture) {
        for (FrameSink* sink : sinks_) {
            sink->on_frame(picture);
        }
    });
}

void VideoPipeline::reset() {
    decoder_.reset();
    for (FrameSink* sink : sinks_) {
        sink->on_stream_reset();
    }
}

} // namespace framebird::video
