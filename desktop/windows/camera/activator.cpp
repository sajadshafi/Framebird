#include "activator.h"

#include "vcam/shared_frames.h"

namespace framebird::vcam {

HRESULT Activator::RuntimeClassInitialize() {
    FB_RETURN_IF_FAILED(MFCreateAttributes(&store_, 4));
    return store_->SetGUID(MFT_TRANSFORM_CLSID_Attribute, kMediaSourceClsid);
}

IFACEMETHODIMP Activator::ActivateObject(REFIID riid, void** object) {
    if (!object) {
        return E_POINTER;
    }
    *object = nullptr;
    if (!source_) {
        // Created on first use, so it sees the attributes Frame Server set on us.
        FB_RETURN_IF_FAILED(Microsoft::WRL::MakeAndInitialize<MediaSource>(&source_, store_.Get()));
    }
    return source_.CopyTo(riid, object);
}

IFACEMETHODIMP Activator::ShutdownObject() {
    return S_OK; // Frame Server shuts the source down itself
}

IFACEMETHODIMP Activator::DetachObject() {
    source_.Reset();
    return S_OK;
}

} // namespace framebird::vcam
