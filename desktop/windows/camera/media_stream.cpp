#include "media_stream.h"

#include "vcam/shared_frames.h"

#include <ksmedia.h>
#include <mferror.h>

#include <algorithm>
#include <array>

namespace framebird::vcam {

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT32 kDefaultFrameRate = 30;
constexpr DWORD kSampleCount = 10;

// Every size is 16:9 like the phone's landscape picture, so apps that pick any
// of them see no bars. Portrait video is shown upright with bars at the sides.
HRESULT make_media_type(const OutputMode& size, IMFMediaType** type) {
    ComPtr<IMFMediaType> nv12;
    FB_RETURN_IF_FAILED(MFCreateMediaType(&nv12));
    nv12->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    nv12->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    nv12->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    nv12->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    nv12->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    nv12->SetUINT32(MF_MT_DEFAULT_STRIDE, size.width);
    nv12->SetUINT32(MF_MT_SAMPLE_SIZE, size.width * size.height * 3 / 2);
    // Uncompressed NV12 at 4K60 is about 6 Gbit/s, more than the attribute holds.
    const uint64_t bitrate = uint64_t{size.width} * size.height * 12 * size.fps;
    nv12->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(std::min<uint64_t>(bitrate, UINT32_MAX)));
    MFSetAttributeSize(nv12.Get(), MF_MT_FRAME_SIZE, size.width, size.height);
    MFSetAttributeRatio(nv12.Get(), MF_MT_FRAME_RATE, size.fps, 1);
    MFSetAttributeRatio(nv12.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    *type = nv12.Detach();
    return S_OK;
}

HRESULT set_stream_attributes(IMFAttributes* attributes, DWORD stream_id) {
    FB_RETURN_IF_FAILED(attributes->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE));
    FB_RETURN_IF_FAILED(attributes->SetUINT32(MF_DEVICESTREAM_STREAM_ID, stream_id));
    FB_RETURN_IF_FAILED(attributes->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1));
    FB_RETURN_IF_FAILED(attributes->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color));
    return S_OK;
}

} // namespace

MediaStream::~MediaStream() {
    if (pacing_timer_) {
        CloseHandle(pacing_timer_);
    }
}

HRESULT MediaStream::RuntimeClassInitialize(IMFMediaSource* source, DWORD stream_id) {
    source_ = source;

    std::array<IMFMediaType*, std::size(kOutputModes)> types{};
    HRESULT hr = S_OK;
    for (size_t i = 0; i < types.size() && SUCCEEDED(hr); ++i) {
        hr = make_media_type(kOutputModes[i], &types[i]);
    }
    if (SUCCEEDED(hr)) {
        hr = MFCreateStreamDescriptor(stream_id, static_cast<DWORD>(types.size()), types.data(), &descriptor_);
    }
    if (SUCCEEDED(hr)) {
        ComPtr<IMFMediaTypeHandler> handler;
        hr = descriptor_->GetMediaTypeHandler(&handler);
        if (SUCCEEDED(hr)) {
            hr = handler->SetCurrentMediaType(types[0]);
        }
    }
    for (IMFMediaType* type : types) {
        if (type) {
            type->Release();
        }
    }
    FB_RETURN_IF_FAILED(hr);

    FB_RETURN_IF_FAILED(set_stream_attributes(descriptor_.Get(), stream_id));
    FB_RETURN_IF_FAILED(MFCreateAttributes(&attributes_, 4));
    FB_RETURN_IF_FAILED(set_stream_attributes(attributes_.Get(), stream_id));
    FB_RETURN_IF_FAILED(MFCreateEventQueue(&queue_));

    pacing_timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    return S_OK;
}

HRESULT MediaStream::check_alive_locked() const {
    return shut_down_ ? MF_E_SHUTDOWN : S_OK;
}

// ---- IMFMediaEventGenerator -------------------------------------------------

IFACEMETHODIMP MediaStream::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return queue_->BeginGetEvent(callback, state);
}

IFACEMETHODIMP MediaStream::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return queue_->EndGetEvent(result, event);
}

IFACEMETHODIMP MediaStream::GetEvent(DWORD flags, IMFMediaEvent** event) {
    ComPtr<IMFMediaEventQueue> queue;
    {
        std::scoped_lock lock(mutex_);
        FB_RETURN_IF_FAILED(check_alive_locked());
        queue = queue_;
    }
    return queue->GetEvent(flags, event); // may block: never under the lock
}

IFACEMETHODIMP MediaStream::QueueEvent(MediaEventType type, REFGUID extended_type, HRESULT status,
                                       const PROPVARIANT* item) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return queue_->QueueEventParamVar(type, extended_type, status, item);
}

// ---- IMFMediaStream ---------------------------------------------------------

IFACEMETHODIMP MediaStream::GetMediaSource(IMFMediaSource** source) {
    if (!source) {
        return E_POINTER;
    }
    *source = nullptr;
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return source_.CopyTo(source);
}

IFACEMETHODIMP MediaStream::GetStreamDescriptor(IMFStreamDescriptor** descriptor) {
    if (!descriptor) {
        return E_POINTER;
    }
    *descriptor = nullptr;
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return descriptor_.CopyTo(descriptor);
}

IFACEMETHODIMP MediaStream::RequestSample(IUnknown* token) {
    // Pace delivery to the frame rate: Frame Server asks again as soon as it
    // has a sample, and an unpaced source would spin.
    LONGLONG wait = 0;
    {
        std::scoped_lock lock(mutex_);
        FB_RETURN_IF_FAILED(check_alive_locked());
        if (state_ != MF_STREAM_STATE_RUNNING) {
            return MF_E_INVALIDREQUEST;
        }
        wait = next_due_ - MFGetSystemTime();
    }
    if (wait > 0 && pacing_timer_) {
        LARGE_INTEGER due{};
        due.QuadPart = -wait; // relative, 100 ns units
        if (SetWaitableTimer(pacing_timer_, &due, 0, nullptr, nullptr, FALSE)) {
            WaitForSingleObject(pacing_timer_, static_cast<DWORD>(wait / 10'000 + 50));
        }
    } else if (wait > 0) {
        Sleep(static_cast<DWORD>(wait / 10'000));
    }

    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    if (state_ != MF_STREAM_STATE_RUNNING || !allocator_) {
        return MF_E_INVALIDREQUEST;
    }

    ComPtr<IMFSample> sample;
    FB_RETURN_IF_FAILED(allocator_->AllocateSample(&sample));
    FB_RETURN_IF_FAILED(fill(sample.Get()));

    const LONGLONG now = MFGetSystemTime();
    FB_RETURN_IF_FAILED(sample->SetSampleTime(now));
    FB_RETURN_IF_FAILED(sample->SetSampleDuration(frame_duration_));
    if (token) {
        FB_RETURN_IF_FAILED(sample->SetUnknown(MFSampleExtension_Token, token));
    }
    // Keep a steady cadence, but don't try to catch up after a stall.
    next_due_ = std::max(next_due_ + frame_duration_, now);
    return queue_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
}

HRESULT MediaStream::fill(IMFSample* sample) {
    ComPtr<IMFMediaBuffer> buffer;
    FB_RETURN_IF_FAILED(sample->GetBufferByIndex(0, &buffer));

    ComPtr<IMF2DBuffer2> buffer_2d;
    if (SUCCEEDED(buffer.As(&buffer_2d))) {
        BYTE* scan0 = nullptr;
        LONG pitch = 0;
        BYTE* start = nullptr;
        DWORD length = 0;
        FB_RETURN_IF_FAILED(buffer_2d->Lock2DSize(MF2DBuffer_LockFlags_Write, &scan0, &pitch, &start, &length));
        if (pitch > 0) {
            const auto stride = static_cast<size_t>(pitch);
            reader_.render(scan0, scan0 + stride * height_, stride, width_, height_);
        }
        buffer_2d->Unlock2D();
        return S_OK;
    }

    BYTE* data = nullptr;
    DWORD capacity = 0;
    FB_RETURN_IF_FAILED(buffer->Lock(&data, &capacity, nullptr));
    const DWORD size = width_ * height_ * 3 / 2;
    if (capacity >= size) {
        reader_.render(data, data + size_t{width_} * height_, width_, width_, height_);
    }
    buffer->Unlock();
    return buffer->SetCurrentLength(std::min(size, capacity));
}

// ---- IMFMediaStream2 --------------------------------------------------------

IFACEMETHODIMP MediaStream::SetStreamState(MF_STREAM_STATE state) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    if (state == state_) {
        return S_OK;
    }
    switch (state) {
    case MF_STREAM_STATE_PAUSED:
        if (state_ != MF_STREAM_STATE_RUNNING) {
            return MF_E_INVALID_STATE_TRANSITION;
        }
        state_ = MF_STREAM_STATE_PAUSED;
        return S_OK;
    case MF_STREAM_STATE_RUNNING: return start_locked(nullptr, false);
    case MF_STREAM_STATE_STOPPED: state_ = MF_STREAM_STATE_STOPPED; return S_OK;
    default: return MF_E_INVALID_STATE_TRANSITION;
    }
}

IFACEMETHODIMP MediaStream::GetStreamState(MF_STREAM_STATE* state) {
    if (!state) {
        return E_POINTER;
    }
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    *state = state_;
    return S_OK;
}

// ---- IKsControl: no camera controls are exposed -----------------------------

IFACEMETHODIMP MediaStream::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* bytes_returned) {
    if (bytes_returned) {
        *bytes_returned = 0;
    }
    return kKsNotFound;
}

IFACEMETHODIMP MediaStream::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* bytes_returned) {
    if (bytes_returned) {
        *bytes_returned = 0;
    }
    return kKsNotFound;
}

IFACEMETHODIMP MediaStream::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* bytes_returned) {
    if (bytes_returned) {
        *bytes_returned = 0;
    }
    return kKsNotFound;
}

// ---- Called by MediaSource --------------------------------------------------

HRESULT MediaStream::start(IMFMediaType* type) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return start_locked(type, true);
}

HRESULT MediaStream::start_locked(IMFMediaType* type, bool send_event) {
    BOOL same_type = FALSE;
    if (type && type_) {
        type_->Compare(type, MF_ATTRIBUTES_MATCH_ALL_ITEMS, &same_type);
    }
    if (type && !same_type) {
        type_ = type;
    }
    if (!type_) {
        return MF_E_NOT_INITIALIZED;
    }

    if (state_ != MF_STREAM_STATE_RUNNING || !same_type) {
        if (!allocator_) {
            // Frame Server normally provides one through SetDefaultAllocator.
            ComPtr<IMFVideoSampleAllocatorEx> own;
            FB_RETURN_IF_FAILED(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(&own)));
            allocator_ = own;
        }
        FB_RETURN_IF_FAILED(MFGetAttributeSize(type_.Get(), MF_MT_FRAME_SIZE, &width_, &height_));
        UINT32 numerator = kDefaultFrameRate;
        UINT32 denominator = 1;
        MFGetAttributeRatio(type_.Get(), MF_MT_FRAME_RATE, &numerator, &denominator);
        frame_duration_ = numerator ? 10'000'000LL * std::max<UINT32>(denominator, 1) / numerator : 333'333;
        FB_RETURN_IF_FAILED(allocator_->InitializeSampleAllocator(kSampleCount, type_.Get()));
        next_due_ = 0;
    }

    if (send_event) {
        FB_RETURN_IF_FAILED(queue_->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr));
    }
    state_ = MF_STREAM_STATE_RUNNING;
    return S_OK;
}

HRESULT MediaStream::stop() {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    state_ = MF_STREAM_STATE_STOPPED;
    return queue_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
}

HRESULT MediaStream::set_allocator(IMFVideoSampleAllocator* allocator) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    if (state_ == MF_STREAM_STATE_RUNNING) {
        return MF_E_INVALIDREQUEST;
    }
    allocator_ = allocator;
    return S_OK;
}

HRESULT MediaStream::attributes(IMFAttributes** attributes) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return attributes_.CopyTo(attributes);
}

void MediaStream::shutdown() {
    std::scoped_lock lock(mutex_);
    shut_down_ = true;
    state_ = MF_STREAM_STATE_STOPPED;
    if (queue_) {
        queue_->Shutdown();
    }
    source_.Reset(); // breaks the source ↔ stream reference cycle
    allocator_.Reset();
}

} // namespace framebird::vcam
