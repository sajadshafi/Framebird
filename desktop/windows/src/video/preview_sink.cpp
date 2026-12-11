#include "video/preview_sink.h"

#include "video/color_convert.h"

namespace framebird::video {

namespace {

// Larger pictures (4K) are previewed at half size.
constexpr uint32_t kFullSizeLimit = 1920;

} // namespace

void PreviewSink::on_frame(const DecodedFrame& frame) {
    if (!visible_) {
        return;
    }
    const bool half = frame.width > kFullSizeLimit || frame.height > kFullSizeLimit;
    auto& image = store_.back_buffer();
    image.width = half ? frame.width / 2 : frame.width;
    image.height = half ? frame.height / 2 : frame.height;
    image.pixels.resize(static_cast<size_t>(image.width) * image.height * 4);

    if (half) {
        nv12_to_bgra_half(frame, image.pixels.data(), static_cast<size_t>(image.width) * 4);
    } else {
        nv12_to_bgra(frame, image.pixels.data(), static_cast<size_t>(image.width) * 4);
    }
    store_.commit();
    on_frame_ready_();
}

void PreviewSink::on_stream_reset() {
    store_.clear();
    on_frame_ready_();
}

} // namespace framebird::video
