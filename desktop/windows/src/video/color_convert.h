#pragma once

#include "video/decoded_frame.h"

#include <cstdint>

namespace framebird::video {

// Converts limited-range BT.709 NV12 (what the iPhone encoder emits) to BGRA.
// `dst` must hold frame.height rows of `dst_stride` bytes.
void nv12_to_bgra(const DecodedFrame& frame, uint8_t* dst, size_t dst_stride);

// Same, at half the width and height (one pixel from every 2×2 block). The
// preview never shows more than a window's worth of pixels, so 4K needn't cost
// four times as much to convert. `dst` must hold frame.height / 2 rows.
void nv12_to_bgra_half(const DecodedFrame& frame, uint8_t* dst, size_t dst_stride);

} // namespace framebird::video
