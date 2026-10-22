#pragma once

#include <cstdint>
#include <span>
#include <vector>

// Helpers for moving H.264 between the two common bitstream layouts:
//   AVCC    - each NAL unit prefixed by its big-endian length (what VideoToolbox emits
//             and what the wire protocol carries)
//   Annex-B - each NAL unit prefixed by a 00 00 00 01 start code (what Media Foundation
//             decoders consume and encoders emit)
namespace framebird::avc {

enum class NalType : uint8_t { Slice = 1, Idr = 5, Sei = 6, Sps = 7, Pps = 8, AccessUnitDelimiter = 9 };

[[nodiscard]] inline NalType nal_type(uint8_t first_byte) {
    return static_cast<NalType>(first_byte & 0x1F);
}

// Converts length-prefixed NAL units to Annex-B. Malformed trailing data is dropped.
std::vector<uint8_t> avcc_to_annexb(std::span<const uint8_t> avcc, size_t length_size = 4);

// Builds an Annex-B buffer holding SPS and PPS, to prepend to keyframes.
std::vector<uint8_t> parameter_sets_annexb(std::span<const uint8_t> sps, std::span<const uint8_t> pps);

// Splits an Annex-B stream into its NAL units (without start codes).
std::vector<std::span<const uint8_t>> split_annexb(std::span<const uint8_t> annexb);

// Appends one NAL unit with a 4-byte length prefix.
void append_avcc_nal(std::vector<uint8_t>& out, std::span<const uint8_t> nal);

} // namespace framebird::avc
