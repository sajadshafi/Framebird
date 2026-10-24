#pragma once

#include "media_source.h"
#include "module.h"

#include <mfidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>

namespace framebird::vcam {

// What Frame Server creates from the registered CLSID: an IMFActivate whose
// attributes it fills in before asking for the media source.
class Activator final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          Microsoft::WRL::ChainInterfaces<IMFActivate, IMFAttributes>> {
public:
    HRESULT RuntimeClassInitialize();

    // IMFActivate
    IFACEMETHODIMP ActivateObject(REFIID riid, void** object) override;
    IFACEMETHODIMP ShutdownObject() override;
    IFACEMETHODIMP DetachObject() override;

    // IMFAttributes, forwarded to the inner store
    IFACEMETHODIMP GetItem(REFGUID key, PROPVARIANT* item) override { return store_->GetItem(key, item); }
    IFACEMETHODIMP GetItemType(REFGUID key, MF_ATTRIBUTE_TYPE* type) override { return store_->GetItemType(key, type); }
    IFACEMETHODIMP CompareItem(REFGUID key, REFPROPVARIANT item, BOOL* result) override {
        return store_->CompareItem(key, item, result);
    }
    IFACEMETHODIMP Compare(IMFAttributes* theirs, MF_ATTRIBUTES_MATCH_TYPE type, BOOL* result) override {
        return store_->Compare(theirs, type, result);
    }
    IFACEMETHODIMP GetUINT32(REFGUID key, UINT32* item) override { return store_->GetUINT32(key, item); }
    IFACEMETHODIMP GetUINT64(REFGUID key, UINT64* item) override { return store_->GetUINT64(key, item); }
    IFACEMETHODIMP GetDouble(REFGUID key, double* item) override { return store_->GetDouble(key, item); }
    IFACEMETHODIMP GetGUID(REFGUID key, GUID* item) override { return store_->GetGUID(key, item); }
    IFACEMETHODIMP GetStringLength(REFGUID key, UINT32* length) override {
        return store_->GetStringLength(key, length);
    }
    IFACEMETHODIMP GetString(REFGUID key, LPWSTR item, UINT32 size, UINT32* length) override {
        return store_->GetString(key, item, size, length);
    }
    IFACEMETHODIMP GetAllocatedString(REFGUID key, LPWSTR* item, UINT32* length) override {
        return store_->GetAllocatedString(key, item, length);
    }
    IFACEMETHODIMP GetBlobSize(REFGUID key, UINT32* size) override { return store_->GetBlobSize(key, size); }
    IFACEMETHODIMP GetBlob(REFGUID key, UINT8* buffer, UINT32 size, UINT32* length) override {
        return store_->GetBlob(key, buffer, size, length);
    }
    IFACEMETHODIMP GetAllocatedBlob(REFGUID key, UINT8** buffer, UINT32* size) override {
        return store_->GetAllocatedBlob(key, buffer, size);
    }
    IFACEMETHODIMP GetUnknown(REFGUID key, REFIID riid, LPVOID* object) override {
        return store_->GetUnknown(key, riid, object);
    }
    IFACEMETHODIMP SetItem(REFGUID key, REFPROPVARIANT item) override { return store_->SetItem(key, item); }
    IFACEMETHODIMP DeleteItem(REFGUID key) override { return store_->DeleteItem(key); }
    IFACEMETHODIMP DeleteAllItems() override { return store_->DeleteAllItems(); }
    IFACEMETHODIMP SetUINT32(REFGUID key, UINT32 item) override { return store_->SetUINT32(key, item); }
    IFACEMETHODIMP SetUINT64(REFGUID key, UINT64 item) override { return store_->SetUINT64(key, item); }
    IFACEMETHODIMP SetDouble(REFGUID key, double item) override { return store_->SetDouble(key, item); }
    IFACEMETHODIMP SetGUID(REFGUID key, REFGUID item) override { return store_->SetGUID(key, item); }
    IFACEMETHODIMP SetString(REFGUID key, LPCWSTR item) override { return store_->SetString(key, item); }
    IFACEMETHODIMP SetBlob(REFGUID key, const UINT8* buffer, UINT32 size) override {
        return store_->SetBlob(key, buffer, size);
    }
    IFACEMETHODIMP SetUnknown(REFGUID key, IUnknown* item) override { return store_->SetUnknown(key, item); }
    IFACEMETHODIMP LockStore() override { return store_->LockStore(); }
    IFACEMETHODIMP UnlockStore() override { return store_->UnlockStore(); }
    IFACEMETHODIMP GetCount(UINT32* count) override { return store_->GetCount(count); }
    IFACEMETHODIMP GetItemByIndex(UINT32 index, GUID* key, PROPVARIANT* item) override {
        return store_->GetItemByIndex(index, key, item);
    }
    IFACEMETHODIMP CopyAllItems(IMFAttributes* destination) override { return store_->CopyAllItems(destination); }

private:
    ModuleReference module_reference_;
    Microsoft::WRL::ComPtr<IMFAttributes> store_;
    Microsoft::WRL::ComPtr<MediaSource> source_;
};

} // namespace framebird::vcam
