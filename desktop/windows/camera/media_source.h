#pragma once

#include "media_stream.h"
#include "module.h"

#include <mfidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <mutex>

namespace framebird::vcam {

// The Media Foundation source behind "Framebird Camera": one live NV12 video
// stream, no controls. Frame Server creates it through Activator.
class MediaSource final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::ChainInterfaces<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>, IMFGetService,
          IKsControl, IMFSampleAllocatorControl> {
public:
    MediaSource() = default;

    HRESULT RuntimeClassInitialize(IMFAttributes* activate_attributes);

    // IMFMediaEventGenerator
    IFACEMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    IFACEMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    IFACEMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    IFACEMETHODIMP QueueEvent(MediaEventType type, REFGUID extended_type, HRESULT status,
                              const PROPVARIANT* item) override;

    // IMFMediaSource
    IFACEMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) override;
    IFACEMETHODIMP GetCharacteristics(DWORD* characteristics) override;
    IFACEMETHODIMP Pause() override;
    IFACEMETHODIMP Shutdown() override;
    IFACEMETHODIMP Start(IMFPresentationDescriptor* descriptor, const GUID* time_format,
                         const PROPVARIANT* start_position) override;
    IFACEMETHODIMP Stop() override;

    // IMFMediaSourceEx
    IFACEMETHODIMP GetSourceAttributes(IMFAttributes** attributes) override;
    IFACEMETHODIMP GetStreamAttributes(DWORD stream_id, IMFAttributes** attributes) override;
    IFACEMETHODIMP SetD3DManager(IUnknown* manager) override;

    // IMFGetService
    IFACEMETHODIMP GetService(REFGUID service, REFIID riid, LPVOID* object) override;

    // IMFSampleAllocatorControl
    IFACEMETHODIMP SetDefaultAllocator(DWORD stream_id, IUnknown* allocator) override;
    IFACEMETHODIMP GetAllocatorUsage(DWORD stream_id, DWORD* input_stream_id, MFSampleAllocatorUsage* usage) override;

    // IKsControl
    IFACEMETHODIMP KsProperty(PKSPROPERTY property, ULONG property_length, LPVOID data, ULONG data_length,
                              ULONG* bytes_returned) override;
    IFACEMETHODIMP KsMethod(PKSMETHOD method, ULONG method_length, LPVOID data, ULONG data_length,
                            ULONG* bytes_returned) override;
    IFACEMETHODIMP KsEvent(PKSEVENT event, ULONG event_length, LPVOID data, ULONG data_length,
                           ULONG* bytes_returned) override;

private:
    static constexpr DWORD kStreamId = 0;

    HRESULT check_alive_locked() const;

    ModuleReference module_reference_;
    std::mutex mutex_;
    bool shut_down_ = false;
    bool stream_selected_ = false;

    Microsoft::WRL::ComPtr<IMFAttributes> attributes_;
    Microsoft::WRL::ComPtr<IMFMediaEventQueue> queue_;
    Microsoft::WRL::ComPtr<IMFPresentationDescriptor> descriptor_;
    Microsoft::WRL::ComPtr<MediaStream> stream_;
};

} // namespace framebird::vcam
