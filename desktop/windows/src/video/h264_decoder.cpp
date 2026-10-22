#include "video/h264_decoder.h"

#include "platform/com_apartment.h"
#include "platform/win_error.h"

#include <framebird/util/log.hpp>
#include <framebird/video/avc.hpp>

#include <codecapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <wmcodecdsp.h>

#include <algorithm>
#include <cstring>

namespace framebird::video {

using Microsoft::WRL::ComPtr;

namespace {

constexpr LONGLONG kHundredNsPerUs = 10;

ComPtr<IMFSample> make_sample(std::span<const uint8_t> bytes, uint64_t pts_us) {
    ComPtr<IMFMediaBuffer> buffer;
    win::check(MFCreateMemoryBuffer(static_cast<DWORD>(bytes.size()), &buffer), "MFCreateMemoryBuffer");

    BYTE* data = nullptr;
    win::check(buffer->Lock(&data, nullptr, nullptr), "IMFMediaBuffer::Lock");
    std::memcpy(data, bytes.data(), bytes.size());
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(bytes.size()));

    ComPtr<IMFSample> sample;
    win::check(MFCreateSample(&sample), "MFCreateSample");
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(static_cast<LONGLONG>(pts_us) * kHundredNsPerUs);
    return sample;
}

} // namespace

void H264Decoder::configure(const protocol::StreamFormat& format) {
    reset();
    win::ensure_com_on_this_thread();

    win::check(CoCreateInstance(CLSID_CMSH264DecoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&transform_)),
               "create H.264 decoder");

    ComPtr<IMFAttributes> attributes;
    if (SUCCEEDED(transform_->GetAttributes(&attributes))) {
        attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
    }

    ComPtr<IMFMediaType> input;
    win::check(MFCreateMediaType(&input), "MFCreateMediaType");
    input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(input.Get(), MF_MT_FRAME_SIZE, format.width, format.height);
    MFSetAttributeRatio(input.Get(), MF_MT_FRAME_RATE, format.fps, 1);
    win::check(transform_->SetInputType(0, input.Get(), 0), "set decoder input type");

    visible_width_ = format.width;
    visible_height_ = format.height;
    negotiate_output_type();

    transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

    parameter_sets_ = avc::parameter_sets_annexb(format.sps, format.pps);
    waiting_for_keyframe_ = true;
}

void H264Decoder::reset() {
    if (transform_) {
        transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        transform_.Reset();
    }
    parameter_sets_.clear();
    waiting_for_keyframe_ = true;
}

void H264Decoder::negotiate_output_type() {
    for (DWORD index = 0;; ++index) {
        ComPtr<IMFMediaType> type;
        const HRESULT hr = transform_->GetOutputAvailableType(0, index, &type);
        if (hr == MF_E_NO_MORE_TYPES) {
            throw win::HResultError(hr, "decoder offers no NV12 output");
        }
        win::check(hr, "GetOutputAvailableType");

        GUID subtype{};
        if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) || subtype != MFVideoFormat_NV12) {
            continue;
        }
        win::check(transform_->SetOutputType(0, type.Get(), 0), "set decoder output type");

        MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &coded_width_, &coded_height_);
        default_stride_ = MFGetAttributeUINT32(type.Get(), MF_MT_DEFAULT_STRIDE, coded_width_);

        // The visible area is smaller than the 16-aligned surface (1080 inside 1088).
        MFVideoArea aperture{};
        if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&aperture),
                                    sizeof(aperture), nullptr))) {
            visible_width_ = static_cast<uint32_t>(aperture.Area.cx);
            visible_height_ = static_cast<uint32_t>(aperture.Area.cy);
        }
        visible_width_ = std::min(visible_width_ ? visible_width_ : coded_width_, coded_width_);
        visible_height_ = std::min(visible_height_ ? visible_height_ : coded_height_, coded_height_);
        return;
    }
}

bool H264Decoder::decode(const protocol::VideoFrame& frame, const FrameCallback& on_frame) {
    if (!transform_) {
        return false;
    }
    if (waiting_for_keyframe_ && !frame.keyframe) {
        return false;
    }

    std::vector<uint8_t> annexb;
    if (frame.keyframe) {
        annexb = parameter_sets_;
    }
    const auto body = avc::avcc_to_annexb(frame.data);
    annexb.insert(annexb.end(), body.begin(), body.end());

    try {
        const ComPtr<IMFSample> sample = make_sample(annexb, frame.pts_us);
        HRESULT hr = transform_->ProcessInput(0, sample.Get(), 0);
        if (hr == MF_E_NOTACCEPTING) {
            drain_output(on_frame);
            hr = transform_->ProcessInput(0, sample.Get(), 0);
        }
        win::check(hr, "ProcessInput");
        drain_output(on_frame);
        waiting_for_keyframe_ = false;
        return true;
    } catch (const win::HResultError& error) {
        log_warning("decode failed: {}", error.what());
        transform_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
        waiting_for_keyframe_ = true;
        return false;
    }
}

void H264Decoder::drain_output(const FrameCallback& on_frame) {
    for (;;) {
        MFT_OUTPUT_STREAM_INFO info{};
        win::check(transform_->GetOutputStreamInfo(0, &info), "GetOutputStreamInfo");
        const bool decoder_allocates =
            (info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;

        ComPtr<IMFSample> sample;
        if (!decoder_allocates) {
            ComPtr<IMFMediaBuffer> buffer;
            win::check(MFCreateMemoryBuffer(info.cbSize, &buffer), "MFCreateMemoryBuffer");
            win::check(MFCreateSample(&sample), "MFCreateSample");
            sample->AddBuffer(buffer.Get());
        }

        MFT_OUTPUT_DATA_BUFFER output{};
        output.pSample = sample.Get();
        DWORD status = 0;
        const HRESULT hr = transform_->ProcessOutput(0, 1, &output, &status);
        if (output.pEvents) {
            output.pEvents->Release();
        }

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
            return;
        }
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            negotiate_output_type();
            continue;
        }
        win::check(hr, "ProcessOutput");

        deliver(output.pSample, on_frame);
        if (decoder_allocates && output.pSample) {
            output.pSample->Release();
        }
    }
}

void H264Decoder::deliver(IMFSample* sample, const FrameCallback& on_frame) {
    ComPtr<IMFMediaBuffer> buffer;
    win::check(sample->ConvertToContiguousBuffer(&buffer), "ConvertToContiguousBuffer");

    LONGLONG time = 0;
    sample->GetSampleTime(&time);

    DecodedFrame frame;
    frame.width = visible_width_ & ~1u;
    frame.height = visible_height_ & ~1u;
    frame.pts_us = static_cast<uint64_t>(time / kHundredNsPerUs);

    // Prefer the 2D interface: it reports the real pitch of the surface.
    ComPtr<IMF2DBuffer> buffer_2d;
    if (SUCCEEDED(buffer.As(&buffer_2d))) {
        BYTE* scan0 = nullptr;
        LONG pitch = 0;
        win::check(buffer_2d->Lock2D(&scan0, &pitch), "Lock2D");
        frame.y_plane = scan0;
        frame.y_stride = static_cast<size_t>(pitch);
        frame.uv_plane = scan0 + static_cast<size_t>(pitch) * coded_height_;
        frame.uv_stride = frame.y_stride;
        on_frame(frame);
        buffer_2d->Unlock2D();
        return;
    }

    BYTE* data = nullptr;
    win::check(buffer->Lock(&data, nullptr, nullptr), "IMFMediaBuffer::Lock");
    frame.y_plane = data;
    frame.y_stride = default_stride_;
    frame.uv_plane = data + static_cast<size_t>(default_stride_) * coded_height_;
    frame.uv_stride = default_stride_;
    on_frame(frame);
    buffer->Unlock();
}

} // namespace framebird::video
