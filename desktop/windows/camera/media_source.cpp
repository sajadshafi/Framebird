#include "media_source.h"

#include <ksmedia.h>
#include <mferror.h>
#include <propvarutil.h>

namespace framebird::vcam {

using Microsoft::WRL::ComPtr;

HRESULT MediaSource::RuntimeClassInitialize(IMFAttributes* activate_attributes) {
    FB_RETURN_IF_FAILED(MFCreateAttributes(&attributes_, 4));
    if (activate_attributes) {
        FB_RETURN_IF_FAILED(activate_attributes->CopyAllItems(attributes_.Get()));
    }

    // The legacy profile is mandatory: it lets profile-unaware apps use the camera.
    ComPtr<IMFSensorProfileCollection> profiles;
    ComPtr<IMFSensorProfile> legacy;
    FB_RETURN_IF_FAILED(MFCreateSensorProfileCollection(&profiles));
    FB_RETURN_IF_FAILED(MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, &legacy));
    FB_RETURN_IF_FAILED(legacy->AddProfileFilter(kStreamId, L"((RES==;FRT<=60,1;SUT==))"));
    FB_RETURN_IF_FAILED(profiles->AddProfile(legacy.Get()));
    FB_RETURN_IF_FAILED(attributes_->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, profiles.Get()));

    FB_RETURN_IF_FAILED(Microsoft::WRL::MakeAndInitialize<MediaStream>(&stream_, this, kStreamId));

    ComPtr<IMFStreamDescriptor> stream_descriptor;
    FB_RETURN_IF_FAILED(stream_->GetStreamDescriptor(&stream_descriptor));
    IMFStreamDescriptor* descriptors[] = {stream_descriptor.Get()};
    FB_RETURN_IF_FAILED(MFCreatePresentationDescriptor(1, descriptors, &descriptor_));
    FB_RETURN_IF_FAILED(MFCreateEventQueue(&queue_));
    return S_OK;
}

HRESULT MediaSource::check_alive_locked() const {
    return shut_down_ ? MF_E_SHUTDOWN : S_OK;
}

// ---- IMFMediaEventGenerator -------------------------------------------------

IFACEMETHODIMP MediaSource::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return queue_->BeginGetEvent(callback, state);
}

IFACEMETHODIMP MediaSource::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return queue_->EndGetEvent(result, event);
}

IFACEMETHODIMP MediaSource::GetEvent(DWORD flags, IMFMediaEvent** event) {
    ComPtr<IMFMediaEventQueue> queue;
    {
        std::scoped_lock lock(mutex_);
        FB_RETURN_IF_FAILED(check_alive_locked());
        queue = queue_;
    }
    return queue->GetEvent(flags, event); // may block: never under the lock
}

IFACEMETHODIMP MediaSource::QueueEvent(MediaEventType type, REFGUID extended_type, HRESULT status,
                                       const PROPVARIANT* item) {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return queue_->QueueEventParamVar(type, extended_type, status, item);
}

// ---- IMFMediaSource ---------------------------------------------------------

IFACEMETHODIMP MediaSource::CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) {
    if (!descriptor) {
        return E_POINTER;
    }
    *descriptor = nullptr;
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    return descriptor_->Clone(descriptor);
}

IFACEMETHODIMP MediaSource::GetCharacteristics(DWORD* characteristics) {
    if (!characteristics) {
        return E_POINTER;
    }
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    *characteristics = MFMEDIASOURCE_IS_LIVE;
    return S_OK;
}

IFACEMETHODIMP MediaSource::Pause() {
    return MF_E_INVALID_STATE_TRANSITION; // live source
}

IFACEMETHODIMP MediaSource::Start(IMFPresentationDescriptor* descriptor, const GUID* time_format,
                                  const PROPVARIANT* start_position) {
    if (!descriptor || !start_position) {
        return E_INVALIDARG;
    }
    if (time_format && *time_format != GUID_NULL) {
        return MF_E_UNSUPPORTED_TIME_FORMAT;
    }

    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());

    DWORD count = 0;
    FB_RETURN_IF_FAILED(descriptor->GetStreamDescriptorCount(&count));
    if (count != 1) {
        return E_INVALIDARG;
    }

    BOOL selected = FALSE;
    ComPtr<IMFStreamDescriptor> stream_descriptor;
    FB_RETURN_IF_FAILED(descriptor->GetStreamDescriptorByIndex(0, &selected, &stream_descriptor));
    DWORD id = 0;
    FB_RETURN_IF_FAILED(stream_descriptor->GetStreamIdentifier(&id));
    if (id != kStreamId) {
        return E_INVALIDARG;
    }

    if (selected) {
        ComPtr<IMFMediaTypeHandler> handler;
        ComPtr<IMFMediaType> type;
        FB_RETURN_IF_FAILED(stream_descriptor->GetMediaTypeHandler(&handler));
        FB_RETURN_IF_FAILED(handler->GetCurrentMediaType(&type));

        FB_RETURN_IF_FAILED(descriptor_->SelectStream(0));
        FB_RETURN_IF_FAILED(queue_->QueueEventParamUnk(stream_selected_ ? MEUpdatedStream : MENewStream, GUID_NULL,
                                                       S_OK, static_cast<IMFMediaStream*>(stream_.Get())));
        FB_RETURN_IF_FAILED(stream_->start(type.Get()));
        stream_selected_ = true;
    } else if (stream_selected_) {
        FB_RETURN_IF_FAILED(descriptor_->DeselectStream(0));
        FB_RETURN_IF_FAILED(stream_->stop());
        stream_selected_ = false;
    }

    PROPVARIANT time;
    FB_RETURN_IF_FAILED(InitPropVariantFromInt64(MFGetSystemTime(), &time));
    const HRESULT hr = queue_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time);
    PropVariantClear(&time);
    return hr;
}

IFACEMETHODIMP MediaSource::Stop() {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());

    if (stream_selected_) {
        FB_RETURN_IF_FAILED(stream_->stop());
        FB_RETURN_IF_FAILED(descriptor_->DeselectStream(0));
        stream_selected_ = false;
    }

    PROPVARIANT time;
    FB_RETURN_IF_FAILED(InitPropVariantFromInt64(MFGetSystemTime(), &time));
    const HRESULT hr = queue_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, &time);
    PropVariantClear(&time);
    return hr;
}

IFACEMETHODIMP MediaSource::Shutdown() {
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    shut_down_ = true;
    queue_->Shutdown();
    stream_->shutdown();
    return S_OK;
}

// ---- IMFMediaSourceEx -------------------------------------------------------

IFACEMETHODIMP MediaSource::GetSourceAttributes(IMFAttributes** attributes) {
    if (!attributes) {
        return E_POINTER;
    }
    *attributes = nullptr;
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    // Must be the store itself, not a copy: upstream components write to it.
    return attributes_.CopyTo(attributes);
}

IFACEMETHODIMP MediaSource::GetStreamAttributes(DWORD stream_id, IMFAttributes** attributes) {
    if (!attributes) {
        return E_POINTER;
    }
    *attributes = nullptr;
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    if (stream_id != kStreamId) {
        return MF_E_INVALIDSTREAMNUMBER;
    }
    return stream_->attributes(attributes);
}

IFACEMETHODIMP MediaSource::SetD3DManager(IUnknown*) {
    // Frames are produced on the CPU; system-memory samples work for every client.
    return S_OK;
}

// ---- IMFGetService ----------------------------------------------------------

IFACEMETHODIMP MediaSource::GetService(REFGUID, REFIID, LPVOID* object) {
    if (object) {
        *object = nullptr;
    }
    return MF_E_UNSUPPORTED_SERVICE;
}

// ---- IMFSampleAllocatorControl ----------------------------------------------

IFACEMETHODIMP MediaSource::SetDefaultAllocator(DWORD stream_id, IUnknown* allocator) {
    if (!allocator) {
        return E_POINTER;
    }
    std::scoped_lock lock(mutex_);
    FB_RETURN_IF_FAILED(check_alive_locked());
    if (stream_id != kStreamId) {
        return MF_E_INVALIDSTREAMNUMBER;
    }
    ComPtr<IMFVideoSampleAllocator> video_allocator;
    FB_RETURN_IF_FAILED(allocator->QueryInterface(IID_PPV_ARGS(&video_allocator)));
    return stream_->set_allocator(video_allocator.Get());
}

IFACEMETHODIMP MediaSource::GetAllocatorUsage(DWORD stream_id, DWORD* input_stream_id, MFSampleAllocatorUsage* usage) {
    if (!input_stream_id || !usage) {
        return E_POINTER;
    }
    if (stream_id != kStreamId) {
        return MF_E_INVALIDSTREAMNUMBER;
    }
    *input_stream_id = stream_id;
    *usage = MFSampleAllocatorUsage_UsesProvidedAllocator;
    return S_OK;
}

// ---- IKsControl: no camera controls are exposed -----------------------------

IFACEMETHODIMP MediaSource::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* bytes_returned) {
    if (bytes_returned) {
        *bytes_returned = 0;
    }
    return kKsNotFound;
}

IFACEMETHODIMP MediaSource::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* bytes_returned) {
    if (bytes_returned) {
        *bytes_returned = 0;
    }
    return kKsNotFound;
}

IFACEMETHODIMP MediaSource::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* bytes_returned) {
    if (bytes_returned) {
        *bytes_returned = 0;
    }
    return kKsNotFound;
}

} // namespace framebird::vcam
