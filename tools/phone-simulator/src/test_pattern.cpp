#include "test_pattern.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace framebird::sim {
namespace {

struct Yuv {
    uint8_t y, u, v;
};

// BT.709 limited-range colour bars.
constexpr std::array<Yuv, 7> kBars = {{
    {180, 128, 128}, // white
    {168, 44, 136},  // yellow
    {145, 147, 44},  // cyan
    {133, 63, 52},   // green
    {63, 193, 204},  // magenta
    {51, 109, 212},  // red
    {28, 212, 120},  // blue
}};

void fill_block(std::vector<uint8_t>& nv12, uint32_t width, uint32_t height, uint32_t x0, uint32_t y0, uint32_t w,
                uint32_t h, Yuv color) {
    uint8_t* luma = nv12.data();
    uint8_t* chroma = nv12.data() + static_cast<size_t>(width) * height;
    const uint32_t x1 = std::min(x0 + w, width);
    const uint32_t y1 = std::min(y0 + h, height);
    for (uint32_t y = y0; y < y1; ++y) {
        std::memset(luma + static_cast<size_t>(y) * width + x0, color.y, x1 - x0);
    }
    for (uint32_t y = y0 / 2; y < y1 / 2; ++y) {
        uint8_t* row = chroma + static_cast<size_t>(y) * width;
        for (uint32_t x = x0 & ~1u; x + 1 < x1; x += 2) {
            row[x] = color.u;
            row[x + 1] = color.v;
        }
    }
}

} // namespace

void draw_test_pattern(std::vector<uint8_t>& nv12, uint32_t width, uint32_t height, uint64_t frame_index,
                       protocol::CameraPosition camera) {
    nv12.resize(static_cast<size_t>(width) * height * 3 / 2);

    // Background: dark slate for the rear camera, deep teal for the front one.
    const Yuv background = camera == protocol::CameraPosition::Back ? Yuv{40, 136, 120} : Yuv{52, 140, 104};
    fill_block(nv12, width, height, 0, 0, width, height, background);

    // Colour bars across the upper half.
    const uint32_t bar_w = width / static_cast<uint32_t>(kBars.size());
    for (size_t i = 0; i < kBars.size(); ++i) {
        fill_block(nv12, width, height, static_cast<uint32_t>(i) * bar_w, height / 8, bar_w, height * 3 / 8,
                   kBars[i]);
    }

    // A white bar sweeping left to right shows motion and smoothness.
    const uint32_t sweep_x = static_cast<uint32_t>((frame_index * 8) % width);
    fill_block(nv12, width, height, sweep_x, height * 9 / 16, width / 64 + 2, height / 4, {235, 128, 128});

    // A bouncing accent-coloured block.
    const uint32_t size = height / 6;
    const uint32_t range_x = width - size;
    const uint32_t range_y = height / 4;
    const uint64_t tx = (frame_index * 6) % (2 * range_x);
    const uint64_t ty = (frame_index * 3) % (2 * range_y);
    const auto bx = static_cast<uint32_t>(tx < range_x ? tx : 2 * range_x - tx);
    const auto by = static_cast<uint32_t>(height * 5 / 8 + (ty < range_y ? ty : 2 * range_y - ty) / 2);
    fill_block(nv12, width, height, bx & ~1u, by & ~1u, size, size, {150, 140, 76});
}

} // namespace framebird::sim
