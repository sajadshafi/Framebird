// FramebirdCamera.dll: the COM server for the "Framebird Camera" media source.
//
// Framebird.exe registers it once, elevated, in HKLM (a virtual camera source
// can't be registered per user, because Frame Server loads it from services).
// `regsvr32 FramebirdCamera.dll` does the same for development.

#include "activator.h"
#include "module.h"
#include "vcam/shared_frames.h"

#include <wrl/implements.h>

#include <string>

using framebird::vcam::Activator;
using framebird::vcam::g_module_references;
using framebird::vcam::kMediaSourceClsid;
using framebird::vcam::kMediaSourceClsidString;
using framebird::vcam::ModuleReference;
using Microsoft::WRL::ComPtr;

namespace {

HMODULE g_module = nullptr;

class ClassFactory final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IClassFactory> {
public:
    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** object) override {
        if (!object) {
            return E_POINTER;
        }
        *object = nullptr;
        if (outer) {
            return CLASS_E_NOAGGREGATION;
        }
        ComPtr<Activator> activator;
        FB_RETURN_IF_FAILED(Microsoft::WRL::MakeAndInitialize<Activator>(&activator));
        return activator.CopyTo(riid, object);
    }

    IFACEMETHODIMP LockServer(BOOL lock) override {
        lock ? ++g_module_references : --g_module_references;
        return S_OK;
    }

private:
    ModuleReference module_reference_;
};

std::wstring clsid_key() {
    return std::wstring(L"Software\\Classes\\CLSID\\") + kMediaSourceClsidString;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* object) {
    if (!object) {
        return E_POINTER;
    }
    *object = nullptr;
    if (clsid != kMediaSourceClsid) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    ComPtr<ClassFactory> factory = Microsoft::WRL::Make<ClassFactory>();
    return factory ? factory.CopyTo(riid, object) : E_OUTOFMEMORY;
}

STDAPI DllCanUnloadNow() {
    return g_module_references == 0 ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(g_module, path, MAX_PATH);
    if (length == 0 || length == MAX_PATH) {
        return E_FAIL;
    }

    HKEY key = nullptr;
    const std::wstring server = clsid_key() + L"\\InprocServer32";
    LSTATUS status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, server.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                                     nullptr);
    if (status != ERROR_SUCCESS) {
        return HRESULT_FROM_WIN32(status);
    }
    constexpr wchar_t kThreading[] = L"Both";
    status = RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(path),
                            (length + 1) * sizeof(wchar_t));
    if (status == ERROR_SUCCESS) {
        status = RegSetValueExW(key, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(kThreading),
                                sizeof(kThreading));
    }
    RegCloseKey(key);
    return HRESULT_FROM_WIN32(status);
}

STDAPI DllUnregisterServer() {
    const LSTATUS status = RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsid_key().c_str());
    return status == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(status);
}
