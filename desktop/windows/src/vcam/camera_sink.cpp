#include "vcam/camera_sink.h"

#include "vcam/shared_frames.h"

#include <cstring>

namespace framebird::vcam {

namespace {

constexpr uint64_t kOpenRetryMs = 1000;

} // namespace

CameraSink::~CameraSink() {
    on_stream_reset();
    if (view_) {
        UnmapViewOfFile(view_);
    }
    if (section_) {
        CloseHandle(section_);
    }
}

bool CameraSink::open_section() {
    if (view_) {
        return true;
    }
    const uint64_t now = GetTickCount64();
    if (now < next_open_attempt_ms_) {
        return false;
    }
    next_open_attempt_ms_ = now + kOpenRetryMs;

    section_ = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kSectionName);
    if (!section_) {
        return false; // no app has opened the camera yet
    }
    view_ = MapViewOfFile(section_, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, kSectionBytes);
    if (!view_) {
        CloseHandle(section_);
        section_ = nullptr;
        return false;
    }
    return true;
}

void CameraSink::on_frame(const video::DecodedFrame& frame) {
    if (frame.width > kMaxWidth || frame.height > kMaxHeight || !open_section()) {
        return;
    }
    auto* header = static_cast<SharedHeader*>(view_);
    if (header->magic != kMagic || header->version != kVersion) {
        return;
    }

    // Write into the slot the source isn't reading, then publish it.
    const uint32_t index = (header->latest_slot.load(std::memory_order_acquire) + 1) & 1;
    SharedSlot& slot = header->slots[index];
    slot.sequence.fetch_add(1, std::memory_order_acq_rel); // odd: writing

    uint8_t* y = slot_data(view_, index);
    uint8_t* uv = y + size_t{frame.width} * frame.height;
    for (uint32_t row = 0; row < frame.height; ++row) {
        std::memcpy(y + size_t{row} * frame.width, frame.y_plane + row * frame.y_stride, frame.width);
    }
    for (uint32_t row = 0; row < frame.height / 2; ++row) {
        std::memcpy(uv + size_t{row} * frame.width, frame.uv_plane + row * frame.uv_stride, frame.width);
    }
    slot.width = frame.width;
    slot.height = frame.height;

    slot.sequence.fetch_add(1, std::memory_order_release); // even: complete
    header->latest_slot.store(index, std::memory_order_release);
    header->written_at_ms.store(GetTickCount64(), std::memory_order_release);
}

void CameraSink::on_stream_reset() {
    // Apps switch to the idle picture right away instead of holding the last frame.
    if (view_) {
        static_cast<SharedHeader*>(view_)->written_at_ms.store(0, std::memory_order_release);
    }
}

} // namespace framebird::vcam
