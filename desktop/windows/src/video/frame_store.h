#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace framebird::video {

// Double-buffered BGRA image shared between the decode thread (writer) and the
// UI thread (reader). Only the newest frame is kept: the preview never queues.
class FrameStore {
public:
    struct Image {
        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<uint8_t> pixels; // BGRA, stride = width * 4
    };

    // Writer side: fill the back buffer, then commit it.
    Image& back_buffer() { return back_; }
    void commit();

    // Reader side: calls `read` with the newest frame if it's newer than
    // `last_sequence`, and updates `last_sequence`. Returns false otherwise.
    bool read_if_newer(uint64_t& last_sequence, const std::function<void(const Image&)>& read);

    void clear();
    [[nodiscard]] bool has_frame() const;

private:
    mutable std::mutex mutex_;
    Image front_;
    Image back_;
    uint64_t sequence_ = 0;
};

} // namespace framebird::video
