#pragma once

// Contract between Framebird.exe and FramebirdCamera.dll, the media source that
// Windows Frame Server loads for the "Framebird Camera" virtual camera.
//
// Frame Server runs as a service in session 0, so the frames travel through a
// named section in the Global namespace. Creating a Global section needs
// SeCreateGlobalPrivilege, which services have and desktop apps don't, so the
// media source creates it and the app only opens it.
//
// The section holds a header and two NV12 slots. The app writes each decoded
// picture into the slot the source isn't reading and then publishes it; a
// per-slot sequence number (odd while writing) lets the source detect a torn read.

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace framebird::vcam {

// {52B9309E-4F05-4178-B412-4117CC9A1CEB}
inline constexpr CLSID kMediaSourceClsid = {0x52b9309e, 0x4f05, 0x4178, {0xb4, 0x12, 0x41, 0x17, 0xcc, 0x9a, 0x1c, 0xeb}};
inline constexpr wchar_t kMediaSourceClsidString[] = L"{52B9309E-4F05-4178-B412-4117CC9A1CEB}";

inline constexpr wchar_t kMediaSourceDllName[] = L"FramebirdCamera.dll";
inline constexpr wchar_t kDefaultCameraName[] = L"Framebird Camera";

// Versioned, so an app and a media source from different releases never share
// a section with a different layout.
inline constexpr wchar_t kSectionName[] = L"Global\\FramebirdCameraFrames.v2";

inline constexpr uint32_t kMagic = 0x46424346; // "FCBF"
inline constexpr uint32_t kVersion = 2;

// What the camera offers other apps, in this order; the first is the default.
// 30 fps comes first so apps that take the first match stay light. The app only
// offers the phone modes this list can deliver (see Application).
struct OutputMode {
    uint32_t width;
    uint32_t height;
    uint32_t fps;
};

inline constexpr OutputMode kOutputModes[] = {
    {1920, 1080, 30}, {1280, 720, 30}, {640, 360, 30}, {2560, 1440, 30}, {3840, 2160, 30},
    {1920, 1080, 60}, {1280, 720, 60}, {2560, 1440, 60}, {3840, 2160, 60},
};

// The largest picture the app publishes: 4K, landscape or portrait.
inline constexpr size_t kMaxPixels = size_t{3840} * 2160;

inline constexpr size_t kSlotBytes = kMaxPixels * 3 / 2;
inline constexpr size_t kHeaderBytes = 4096;
inline constexpr size_t kSectionBytes = kHeaderBytes + 2 * kSlotBytes;

// A frame older than this is treated as gone: the source shows its idle picture.
inline constexpr uint64_t kFrameTimeoutMs = 1500;

struct SharedSlot {
    std::atomic<uint32_t> sequence; // odd while the app writes the slot
    uint32_t width;
    uint32_t height; // Y plane is width × height, UV plane follows it, both packed
    uint32_t reserved;
};

struct SharedHeader {
    uint32_t magic;
    uint32_t version;
    std::atomic<uint32_t> latest_slot;
    uint32_t reserved;
    std::atomic<uint64_t> written_at_ms; // GetTickCount64() of the newest frame, 0 when stopped
    std::atomic<uint64_t> read_at_ms;    // GetTickCount64() of the source's last read
    SharedSlot slots[2];
};

static_assert(sizeof(SharedHeader) <= kHeaderBytes);
static_assert(std::atomic<uint64_t>::is_always_lock_free);

inline uint8_t* slot_data(void* section, uint32_t slot) {
    return static_cast<uint8_t*>(section) + kHeaderBytes + slot * kSlotBytes;
}

} // namespace framebird::vcam
