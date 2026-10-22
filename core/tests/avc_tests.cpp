#include "test.hpp"

#include "framebird/video/avc.hpp"

using namespace framebird;

TEST_CASE("avc: AVCC converts to Annex-B") {
    const std::vector<uint8_t> avcc{0, 0, 0, 2, 0x65, 0xAA, 0, 0, 0, 1, 0x41};
    const auto annexb = avc::avcc_to_annexb(avcc);
    const std::vector<uint8_t> expected{0, 0, 0, 1, 0x65, 0xAA, 0, 0, 0, 1, 0x41};
    CHECK(annexb == expected);
}

TEST_CASE("avc: truncated AVCC stops at the last complete NAL") {
    const std::vector<uint8_t> avcc{0, 0, 0, 1, 0x41, 0, 0, 0, 9, 0x41};
    CHECK(avc::avcc_to_annexb(avcc).size() == 5);
}

TEST_CASE("avc: Annex-B splits on 3- and 4-byte start codes") {
    const std::vector<uint8_t> stream{0, 0, 0, 1, 0x67, 0x42, 0, 0, 1, 0x68, 0xCE, 0, 0, 0, 1, 0x65, 0x88};
    const auto nals = avc::split_annexb(stream);
    CHECK(nals.size() == 3);
    CHECK(avc::nal_type(nals[0][0]) == avc::NalType::Sps);
    CHECK(avc::nal_type(nals[1][0]) == avc::NalType::Pps);
    CHECK(avc::nal_type(nals[2][0]) == avc::NalType::Idr);
    CHECK(nals[1].size() == 2);
}

TEST_CASE("avc: Annex-B to AVCC and back is lossless") {
    const std::vector<uint8_t> stream{0, 0, 0, 1, 0x65, 0x11, 0x22, 0, 0, 0, 1, 0x41, 0x33};
    std::vector<uint8_t> avcc;
    for (const auto nal : avc::split_annexb(stream)) {
        avc::append_avcc_nal(avcc, nal);
    }
    CHECK(avc::avcc_to_annexb(avcc) == stream);
}
