#include "framebird/video/avc.hpp"

namespace framebird::avc {
namespace {

constexpr uint8_t kStartCode[] = {0, 0, 0, 1};

void append_annexb_nal(std::vector<uint8_t>& out, std::span<const uint8_t> nal) {
    out.insert(out.end(), std::begin(kStartCode), std::end(kStartCode));
    out.insert(out.end(), nal.begin(), nal.end());
}

} // namespace

std::vector<uint8_t> avcc_to_annexb(std::span<const uint8_t> avcc, size_t length_size) {
    std::vector<uint8_t> out;
    out.reserve(avcc.size() + 16);

    size_t offset = 0;
    while (offset + length_size <= avcc.size()) {
        size_t length = 0;
        for (size_t i = 0; i < length_size; ++i) {
            length = (length << 8) | avcc[offset + i];
        }
        offset += length_size;
        if (length == 0 || offset + length > avcc.size()) {
            break;
        }
        append_annexb_nal(out, avcc.subspan(offset, length));
        offset += length;
    }
    return out;
}

std::vector<uint8_t> parameter_sets_annexb(std::span<const uint8_t> sps, std::span<const uint8_t> pps) {
    std::vector<uint8_t> out;
    out.reserve(sps.size() + pps.size() + 8);
    append_annexb_nal(out, sps);
    append_annexb_nal(out, pps);
    return out;
}

std::vector<std::span<const uint8_t>> split_annexb(std::span<const uint8_t> annexb) {
    std::vector<std::span<const uint8_t>> nals;

    // Finds the next 00 00 01 start code at or after `from`; returns size() if none.
    const auto find_start = [&](size_t from) {
        for (size_t i = from; i + 3 <= annexb.size(); ++i) {
            if (annexb[i] == 0 && annexb[i + 1] == 0 && annexb[i + 2] == 1) {
                return i;
            }
        }
        return annexb.size();
    };

    size_t start = find_start(0);
    while (start < annexb.size()) {
        const size_t payload = start + 3;
        size_t next = find_start(payload);
        size_t end = next;
        // A 4-byte start code contributes one extra leading zero to the previous NAL.
        while (end > payload && annexb[end - 1] == 0) {
            --end;
        }
        if (end > payload) {
            nals.push_back(annexb.subspan(payload, end - payload));
        }
        start = next;
    }
    return nals;
}

void append_avcc_nal(std::vector<uint8_t>& out, std::span<const uint8_t> nal) {
    const auto length = static_cast<uint32_t>(nal.size());
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(static_cast<uint8_t>(length >> shift));
    }
    out.insert(out.end(), nal.begin(), nal.end());
}

} // namespace framebird::avc
