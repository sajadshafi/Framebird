#pragma once

#include <mftransform.h>
#include <wrl/client.h>

#include <cstdint>
#include <span>
#include <vector>

namespace framebird::sim {

// Real-time H.264 encoder built on the Media Foundation software encoder MFT.
// Plays the role VideoToolbox plays on the iPhone.
class H264Encoder {
public:
    H264Encoder(uint32_t width, uint32_t height, uint32_t fps, uint32_t bitrate);

    // Encodes one NV12 picture. Returns zero or more Annex-B access units.
    std::vector<std::vector<uint8_t>> encode(std::span<const uint8_t> nv12, uint64_t pts_us);

    void force_keyframe();

private:
    std::vector<std::vector<uint8_t>> drain();

    Microsoft::WRL::ComPtr<IMFTransform> transform_;
    uint32_t fps_;
};

} // namespace framebird::sim
