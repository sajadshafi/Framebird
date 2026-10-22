#pragma once

#include <framebird/protocol/messages.hpp>

#include <cstdint>
#include <vector>

namespace framebird::sim {

// Draws an animated NV12 test card: colour bars, a sweeping bar and a bouncing
// block, tinted differently for the front and rear "cameras" so switching is visible.
void draw_test_pattern(std::vector<uint8_t>& nv12, uint32_t width, uint32_t height, uint64_t frame_index,
                       protocol::CameraPosition camera);

} // namespace framebird::sim
