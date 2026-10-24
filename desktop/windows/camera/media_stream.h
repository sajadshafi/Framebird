#pragma once

#include "frame_reader.h"
#include "module.h"

// IUnknown must be declared before ks.h, or it leaves out IKsControl.
#include <objbase.h>

#include <ks.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mfidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <mutex>

namespace framebird::vcam {

// The camera's single video stream. Frame Server pulls samples with
// RequestSample; each one gets the newest Framebird picture, paced to the
// negotiated frame rate.
class MediaStream final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          Microsoft::WRL::ChainInterfaces<IMFMediaStream2, IMFMediaStream,
                                                                          IMFMediaEventGenerator>,
                                          IKsControl> {
public:
    MediaStream() = default;
    ~MediaStream() override;

    HRESULT RuntimeClassInitialize(IMFMediaSource* source, DWORD stream_id);

    // IMFMediaEventGenerator
    IFACEMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    IFACEMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    IFACEMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    IFACEMETHODIMP QueueEvent(MediaEventType type, REFGUID extended_type, HRESULT status,
                              const PROPVARIANT* item) override;

    // IMFMediaStream
    IFACEMETHODIMP GetMediaSource(IMFMediaSource** source) override;
    IFACEMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** descriptor) override;
    IFACEMETHODIMP RequestSample(IUnknown* token) override;

    // IMFMediaStream2
    IFACEMETHODIMP SetStreamState(MF_STREAM_STATE state) override;
    IFACEMETHODIMP GetStreamState(MF_STREAM_STATE* state) override;

    // IKsControl
    IFACEMETHODIMP KsProperty(PKSPROPERTY property, ULONG property_length, LPVOID data, ULONG data_length,
                              ULONG* bytes_returned) override;
    IFACEMETHODIMP KsMethod(PKSMETHOD method, ULONG method_length, LPVOID data, ULONG data_length,
                            ULONG* bytes_returned) override;
    IFACEMETHODIMP KsEvent(PKSEVENT event, ULONG event_length, LPVOID data, ULONG data_length,
                           ULONG* bytes_returned) override;

    // Called by MediaSource.
    HRESULT start(IMFMediaType* type);
    HRESULT stop();
    HRESULT set_allocator(IMFVideoSampleAllocator* allocator);
    HRESULT attributes(IMFAttributes** attributes);
    void shutdown();

private:
    HRESULT start_locked(IMFMediaType* type, bool send_event);
    HRESULT check_alive_locked() const;
    HRESULT fill(IMFSample* sample);

    ModuleReference module_reference_;
    std::mutex mutex_;
    bool shut_down_ = false;
    MF_STREAM_STATE state_ = MF_STREAM_STATE_STOPPED;

    Microsoft::WRL::ComPtr<IMFMediaSource> source_;
    Microsoft::WRL::ComPtr<IMFMediaEventQueue> queue_;
    Microsoft::WRL::ComPtr<IMFStreamDescriptor> descriptor_;
    Microsoft::WRL::ComPtr<IMFAttributes> attributes_;
    Microsoft::WRL::ComPtr<IMFVideoSampleAllocator> allocator_;
    Microsoft::WRL::ComPtr<IMFMediaType> type_;

    UINT32 width_ = 0;
    UINT32 height_ = 0;
    LONGLONG frame_duration_ = 0; // 100 ns units
    LONGLONG next_due_ = 0;       // MFGetSystemTime() at which the next sample is due
    HANDLE pacing_timer_ = nullptr;

    FrameReader reader_;
};

} // namespace framebird::vcam
