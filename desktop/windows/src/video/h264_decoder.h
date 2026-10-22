#pragma once

#include "video/decoded_frame.h"

#include <framebird/protocol/messages.hpp>

#include <mfapi.h>
#include <mftransform.h>
#include <wrl/client.h>

#include <functional>
#include <vector>

namespace framebird::video {

// Wraps the Media Foundation H.264 decoder MFT in low-latency mode.
// Not thread-safe: use from one thread (the session worker).
class H264Decoder {
public:
    using FrameCallback = std::function<void(const DecodedFrame&)>;

    // (Re)creates the decoder for a new stream. Throws win::HResultError.
    void configure(const protocol::StreamFormat& format);

    // Decodes one access unit and calls `on_frame` for each picture produced.
    // Returns false if the decoder needs a keyframe to continue.
    bool decode(const protocol::VideoFrame& frame, const FrameCallback& on_frame);

    void reset();
    [[nodiscard]] bool configured() const { return transform_ != nullptr; }

private:
    void negotiate_output_type();
    void drain_output(const FrameCallback& on_frame);
    void deliver(IMFSample* sample, const FrameCallback& on_frame);

    Microsoft::WRL::ComPtr<IMFTransform> transform_;
    std::vector<uint8_t> parameter_sets_; // Annex-B SPS + PPS, prepended to keyframes
    uint32_t coded_width_ = 0;  // decoder surface size (16-aligned)
    uint32_t coded_height_ = 0;
    uint32_t visible_width_ = 0;
    uint32_t visible_height_ = 0;
    uint32_t default_stride_ = 0;
    bool waiting_for_keyframe_ = true;
};

} // namespace framebird::video
