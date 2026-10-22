#include "h264_encoder.h"

#include "platform/com_apartment.h"
#include "platform/win_error.h"

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <strmif.h>
#include <wmcodecdsp.h>

#include <cstring>

namespace framebird::sim {

using Microsoft::WRL::ComPtr;

namespace {

void set_codec_value(ICodecAPI* codec, const GUID& property, UINT32 value) {
    VARIANT variant{};
    variant.vt = VT_UI4;
    variant.ulVal = value;
    codec->SetValue(&property, &variant);
}

} // namespace

H264Encoder::H264Encoder(uint32_t width, uint32_t height, uint32_t fps, uint32_t bitrate) : fps_(fps) {
    win::ensure_com_on_this_thread();
    win::check(CoCreateInstance(CLSID_CMSH264EncoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&transform_)),
               "create H.264 encoder");

    ComPtr<ICodecAPI> codec;
    if (SUCCEEDED(transform_.As(&codec))) {
        set_codec_value(codec.Get(), CODECAPI_AVLowLatencyMode, 1);
        set_codec_value(codec.Get(), CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
        set_codec_value(codec.Get(), CODECAPI_AVEncMPVGOPSize, fps * 2);
        set_codec_value(codec.Get(), CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    }

    // Encoders take the output type first.
    ComPtr<IMFMediaType> output;
    win::check(MFCreateMediaType(&output), "MFCreateMediaType");
    output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    output->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
    output->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    output->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Base);
    MFSetAttributeSize(output.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(output.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(output.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    win::check(transform_->SetOutputType(0, output.Get(), 0), "set encoder output type");

    ComPtr<IMFMediaType> input;
    win::check(MFCreateMediaType(&input), "MFCreateMediaType");
    input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(input.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(input.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(input.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    win::check(transform_->SetInputType(0, input.Get(), 0), "set encoder input type");

    transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
}

void H264Encoder::force_keyframe() {
    ComPtr<ICodecAPI> codec;
    if (SUCCEEDED(transform_.As(&codec))) {
        set_codec_value(codec.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);
    }
}

std::vector<std::vector<uint8_t>> H264Encoder::encode(std::span<const uint8_t> nv12, uint64_t pts_us) {
    ComPtr<IMFMediaBuffer> buffer;
    win::check(MFCreateMemoryBuffer(static_cast<DWORD>(nv12.size()), &buffer), "MFCreateMemoryBuffer");
    BYTE* data = nullptr;
    buffer->Lock(&data, nullptr, nullptr);
    std::memcpy(data, nv12.data(), nv12.size());
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(nv12.size()));

    ComPtr<IMFSample> sample;
    win::check(MFCreateSample(&sample), "MFCreateSample");
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(static_cast<LONGLONG>(pts_us) * 10);
    sample->SetSampleDuration(10'000'000 / fps_);

    HRESULT hr = transform_->ProcessInput(0, sample.Get(), 0);
    auto units = drain();
    if (hr == MF_E_NOTACCEPTING) {
        hr = transform_->ProcessInput(0, sample.Get(), 0);
        auto more = drain();
        units.insert(units.end(), more.begin(), more.end());
    }
    win::check(hr, "encoder ProcessInput");
    return units;
}

std::vector<std::vector<uint8_t>> H264Encoder::drain() {
    std::vector<std::vector<uint8_t>> units;
    for (;;) {
        MFT_OUTPUT_STREAM_INFO info{};
        win::check(transform_->GetOutputStreamInfo(0, &info), "GetOutputStreamInfo");

        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        win::check(MFCreateMemoryBuffer(info.cbSize ? info.cbSize : 1024 * 1024, &buffer), "MFCreateMemoryBuffer");
        win::check(MFCreateSample(&sample), "MFCreateSample");
        sample->AddBuffer(buffer.Get());

        MFT_OUTPUT_DATA_BUFFER output{};
        output.pSample = sample.Get();
        DWORD status = 0;
        const HRESULT hr = transform_->ProcessOutput(0, 1, &output, &status);
        if (output.pEvents) {
            output.pEvents->Release();
        }
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
            return units;
        }
        win::check(hr, "encoder ProcessOutput");

        ComPtr<IMFMediaBuffer> contiguous;
        sample->ConvertToContiguousBuffer(&contiguous);
        BYTE* data = nullptr;
        DWORD length = 0;
        contiguous->Lock(&data, nullptr, &length);
        units.emplace_back(data, data + length);
        contiguous->Unlock();
    }
}

} // namespace framebird::sim
