#include "video/frame_store.h"

namespace framebird::video {

void FrameStore::commit() {
    std::scoped_lock lock(mutex_);
    std::swap(front_, back_);
    ++sequence_;
}

bool FrameStore::read_if_newer(uint64_t& last_sequence, const std::function<void(const Image&)>& read) {
    std::scoped_lock lock(mutex_);
    if (sequence_ == last_sequence || front_.pixels.empty()) {
        return false;
    }
    last_sequence = sequence_;
    read(front_);
    return true;
}

void FrameStore::clear() {
    std::scoped_lock lock(mutex_);
    front_ = {};
    ++sequence_;
}

bool FrameStore::has_frame() const {
    std::scoped_lock lock(mutex_);
    return !front_.pixels.empty();
}

} // namespace framebird::video
