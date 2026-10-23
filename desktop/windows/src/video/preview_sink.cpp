#include "video/preview_sink.h"

#include "video/color_convert.h"

namespace framebird::video {

void PreviewSink::on_frame(const DecodedFrame& frame) {
    if (!visible_) {
        return;
    }
    auto& image = store_.back_buffer();
    image.width = frame.width;
    image.height = frame.height;
    image.pixels.resize(static_cast<size_t>(frame.width) * frame.height * 4);

    nv12_to_bgra(frame, image.pixels.data(), static_cast<size_t>(frame.width) * 4);
    store_.commit();
    on_frame_ready_();
}

void PreviewSink::on_stream_reset() {
    store_.clear();
    on_frame_ready_();
}

} // namespace framebird::video
