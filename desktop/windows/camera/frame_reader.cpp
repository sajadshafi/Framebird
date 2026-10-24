#include "frame_reader.h"

#include "vcam/shared_frames.h"

#include <sddl.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace framebird::vcam {

namespace {

constexpr uint64_t kOpenRetryMs = 1000;

constexpr uint8_t kBlackY = 16;
constexpr uint8_t kNeutralChroma = 128;

// Frame Server (Local Service) and Frame Server Monitor (Local System) host the
// source; Framebird.exe runs as the signed-in user and needs to write frames.
constexpr wchar_t kSectionSddl[] = L"D:P(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;BA)(A;;GA;;;AU)";

struct Rect {
    uint32_t x, y, width, height;
};

// Largest rectangle with the source's aspect ratio that fits the output, on even coordinates.
Rect fit(uint32_t src_w, uint32_t src_h, uint32_t dst_w, uint32_t dst_h) {
    uint64_t w = dst_w;
    uint64_t h = uint64_t{src_h} * dst_w / src_w;
    if (h > dst_h) {
        h = dst_h;
        w = uint64_t{src_w} * dst_h / src_h;
    }
    const auto even_w = static_cast<uint32_t>(w) & ~1u;
    const auto even_h = static_cast<uint32_t>(h) & ~1u;
    return {((dst_w - even_w) / 2) & ~1u, ((dst_h - even_h) / 2) & ~1u, even_w, even_h};
}

void fill_rows(uint8_t* plane, size_t pitch, uint32_t row_bytes, uint32_t rows, uint8_t value) {
    for (uint32_t row = 0; row < rows; ++row) {
        std::memset(plane + row * pitch, value, row_bytes);
    }
}

// Bilinear resize of one plane with `channels` interleaved samples per pixel
// (1 for Y, 2 for the CbCr plane). Widths and heights are in pixels.
void scale_plane(const uint8_t* src, size_t src_pitch, uint32_t src_w, uint32_t src_h, uint8_t* dst, size_t dst_pitch,
                 uint32_t dst_w, uint32_t dst_h, uint32_t channels) {
    if (src_w == dst_w && src_h == dst_h) {
        for (uint32_t row = 0; row < dst_h; ++row) {
            std::memcpy(dst + row * dst_pitch, src + row * src_pitch, size_t{dst_w} * channels);
        }
        return;
    }

    // Sample positions in 24.8 fixed point, centred on pixel centres.
    const auto position = [](uint32_t i, uint32_t src, uint32_t dst) {
        const int64_t p = (int64_t{2 * i + 1} * src * 256) / (2 * int64_t{dst}) - 128;
        return static_cast<uint32_t>(std::max<int64_t>(p, 0));
    };

    std::vector<uint32_t> x0(dst_w);
    std::vector<uint32_t> x1(dst_w);
    std::vector<uint32_t> wx(dst_w);
    for (uint32_t i = 0; i < dst_w; ++i) {
        const uint32_t p = position(i, src_w, dst_w);
        x0[i] = std::min(p >> 8, src_w - 1) * channels;
        x1[i] = std::min((p >> 8) + 1, src_w - 1) * channels;
        wx[i] = p & 0xff;
    }

    for (uint32_t row = 0; row < dst_h; ++row) {
        const uint32_t p = position(row, src_h, dst_h);
        const uint8_t* top = src + std::min(p >> 8, src_h - 1) * src_pitch;
        const uint8_t* bottom = src + std::min((p >> 8) + 1, src_h - 1) * src_pitch;
        const uint32_t wy = p & 0xff;
        uint8_t* out = dst + row * dst_pitch;

        for (uint32_t i = 0; i < dst_w; ++i) {
            for (uint32_t c = 0; c < channels; ++c) {
                const uint32_t t = top[x0[i] + c] * (256 - wx[i]) + top[x1[i] + c] * wx[i];
                const uint32_t b = bottom[x0[i] + c] * (256 - wx[i]) + bottom[x1[i] + c] * wx[i];
                *out++ = static_cast<uint8_t>((t * (256 - wy) + b * wy + 32768) >> 16);
            }
        }
    }
}

} // namespace

FrameReader::~FrameReader() {
    if (view_) {
        UnmapViewOfFile(view_);
    }
    if (section_) {
        CloseHandle(section_);
    }
}

bool FrameReader::open_section() {
    if (view_) {
        return true;
    }
    const uint64_t now = GetTickCount64();
    if (now < next_open_attempt_ms_) {
        return false;
    }
    next_open_attempt_ms_ = now + kOpenRetryMs;

    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kSectionSddl, SDDL_REVISION_1, &descriptor, nullptr)) {
        return false;
    }
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    section_ = CreateFileMappingW(INVALID_HANDLE_VALUE, &security, PAGE_READWRITE,
                                  static_cast<DWORD>(uint64_t{kSectionBytes} >> 32),
                                  static_cast<DWORD>(kSectionBytes & 0xffffffff), kSectionName);
    LocalFree(descriptor);

    if (!section_) {
        // Hosts without SeCreateGlobalPrivilege can still use a section that exists.
        section_ = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kSectionName);
        if (!section_) {
            return false;
        }
    }

    view_ = MapViewOfFile(section_, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, kSectionBytes);
    if (!view_) {
        CloseHandle(section_);
        section_ = nullptr;
        return false;
    }

    auto* header = static_cast<SharedHeader*>(view_);
    if (header->magic != kMagic) {
        header->version = kVersion;
        header->magic = kMagic;
    }
    return true;
}

void FrameReader::render(uint8_t* y, uint8_t* uv, size_t pitch, uint32_t width, uint32_t height) {
    if (open_section()) {
        auto* header = static_cast<SharedHeader*>(view_);
        const uint64_t now = GetTickCount64();
        header->read_at_ms.store(now, std::memory_order_relaxed);

        const uint64_t written = header->written_at_ms.load(std::memory_order_acquire);
        if (written != 0 && now - written < kFrameTimeoutMs) {
            const uint32_t index = header->latest_slot.load(std::memory_order_acquire) & 1;
            const SharedSlot& slot = header->slots[index];
            const uint32_t sequence = slot.sequence.load(std::memory_order_acquire);
            const uint32_t src_w = slot.width;
            const uint32_t src_h = slot.height;

            if ((sequence & 1) == 0 && src_w >= 2 && src_h >= 2 && src_w <= kMaxWidth && src_h <= kMaxHeight) {
                const uint8_t* src_y = slot_data(view_, index);
                const uint8_t* src_uv = src_y + size_t{src_w} * src_h;
                const Rect r = fit(src_w, src_h, width, height);

                if (r.width != width || r.height != height) {
                    fill_rows(y, pitch, width, height, kBlackY);
                    fill_rows(uv, pitch, width, height / 2, kNeutralChroma);
                }
                scale_plane(src_y, src_w, src_w, src_h, y + r.y * pitch + r.x, pitch, r.width, r.height, 1);
                scale_plane(src_uv, src_w, src_w / 2, src_h / 2, uv + (r.y / 2) * pitch + r.x, pitch, r.width / 2,
                            r.height / 2, 2);
                // A torn read (the app lapped this slot meanwhile) only costs one imperfect frame.
                return;
            }
        }
    }
    render_idle(y, uv, pitch, width, height);
}

void FrameReader::render_idle(uint8_t* y, uint8_t* uv, size_t pitch, uint32_t width, uint32_t height) {
    if (idle_width_ != width || idle_height_ != height) {
        // Dark background with the Framebird lens mark in the middle.
        idle_.assign(size_t{width} * height * 3 / 2, kNeutralChroma);
        std::memset(idle_.data(), 28, size_t{width} * height);

        const float cx = width / 2.0f;
        const float cy = height / 2.0f;
        const float ring = height / 9.0f;
        const float thickness = std::max(2.0f, height / 70.0f);
        const float dot = ring * 0.38f;
        for (uint32_t row = 0; row < height; ++row) {
            for (uint32_t col = 0; col < width; ++col) {
                const float dx = col + 0.5f - cx;
                const float dy = row + 0.5f - cy;
                const float d = std::sqrt(dx * dx + dy * dy);
                if (std::abs(d - ring) <= thickness || d <= dot) {
                    idle_[size_t{row} * width + col] = 120;
                }
            }
        }
        idle_width_ = width;
        idle_height_ = height;
    }

    const uint8_t* idle_uv = idle_.data() + size_t{width} * height;
    for (uint32_t row = 0; row < height; ++row) {
        std::memcpy(y + row * pitch, idle_.data() + size_t{row} * width, width);
    }
    for (uint32_t row = 0; row < height / 2; ++row) {
        std::memcpy(uv + row * pitch, idle_uv + size_t{row} * width, width);
    }
}

} // namespace framebird::vcam
