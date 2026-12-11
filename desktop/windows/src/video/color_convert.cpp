#include "video/color_convert.h"

#include <algorithm>

namespace framebird::video {
namespace {

// BT.709 limited-range coefficients in 16.16 fixed point.
constexpr int kY = 76309;   // 1.164383
constexpr int kRV = 117489; // 1.792741
constexpr int kGU = 13975;  // 0.213249
constexpr int kGV = 34925;  // 0.532909
constexpr int kBU = 138438; // 2.112402

inline uint8_t clamp8(int value) {
    return static_cast<uint8_t>(std::clamp(value >> 16, 0, 255));
}

inline void write_pixel(uint8_t* out, int luma, int r_chroma, int g_chroma, int b_chroma) {
    const int y = (luma - 16) * kY;
    out[0] = clamp8(y + b_chroma);
    out[1] = clamp8(y - g_chroma);
    out[2] = clamp8(y + r_chroma);
    out[3] = 255;
}

} // namespace

void nv12_to_bgra(const DecodedFrame& frame, uint8_t* dst, size_t dst_stride) {
    for (uint32_t row = 0; row < frame.height; ++row) {
        const uint8_t* y_row = frame.y_plane + row * frame.y_stride;
        const uint8_t* uv_row = frame.uv_plane + (row / 2) * frame.uv_stride;
        uint8_t* out = dst + row * dst_stride;

        for (uint32_t col = 0; col < frame.width; col += 2) {
            const int u = uv_row[col] - 128;
            const int v = uv_row[col + 1] - 128;
            const int r_chroma = kRV * v;
            const int g_chroma = kGU * u + kGV * v;
            const int b_chroma = kBU * u;

            write_pixel(out + col * 4, y_row[col], r_chroma, g_chroma, b_chroma);
            if (col + 1 < frame.width) {
                write_pixel(out + (col + 1) * 4, y_row[col + 1], r_chroma, g_chroma, b_chroma);
            }
        }
    }
}

void nv12_to_bgra_half(const DecodedFrame& frame, uint8_t* dst, size_t dst_stride) {
    const uint32_t width = frame.width / 2;
    const uint32_t height = frame.height / 2;
    for (uint32_t row = 0; row < height; ++row) {
        const uint8_t* y_row = frame.y_plane + size_t{row} * 2 * frame.y_stride;
        const uint8_t* uv_row = frame.uv_plane + row * frame.uv_stride;
        uint8_t* out = dst + row * dst_stride;

        for (uint32_t col = 0; col < width; ++col) {
            const int u = uv_row[col * 2] - 128;
            const int v = uv_row[col * 2 + 1] - 128;
            write_pixel(out + col * 4, y_row[col * 2], kRV * v, kGU * u + kGV * v, kBU * u);
        }
    }
}

} // namespace framebird::video
