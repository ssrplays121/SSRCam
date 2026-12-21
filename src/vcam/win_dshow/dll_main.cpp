#include <windows.h>
#include <dshow.h>
#include <atomic>
#include <cstring>
#include <string>

#include "dshow_filter.h"
#include "vcam_shared_mem.h"

namespace {

HMODULE g_module = nullptr;

class SSRCamClassFactory final : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_count_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid,
                                             void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        auto* filter = new ssrcam::vcam::SSRCamFilter();
        HRESULT hr = filter->QueryInterface(riid, ppv);
        filter->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) {
            ++ssrcam::vcam::g_dll_ref_count;
        } else {
            --ssrcam::vcam::g_dll_ref_count;
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_count_{1};
};

bool SetRegString(HKEY root, const wchar_t* subkey, const wchar_t* name, const wchar_t* value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
        return false;
    }
    DWORD bytes = static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t));
    LONG rc = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value), bytes);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

void UnregisterUnderRoot(HKEY root);

HRESULT RegisterUnderRoot(HKEY root, const wchar_t* dll_path) {
    using namespace ssrcam::vcam;
    std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    std::wstring inproc_key = clsid_key + L"\\InprocServer32";
    std::wstring instance_key =
        std::wstring(L"Software\\Classes\\CLSID\\{860BB310-5D01-11D0-BD3B-00A0C911CE86}\\Instance\\") +
        kClsidString;

    if (!SetRegString(root, clsid_key.c_str(), nullptr, kVcamFriendlyName) ||
        !SetRegString(root, inproc_key.c_str(), nullptr, dll_path) ||
        !SetRegString(root, inproc_key.c_str(), L"ThreadingModel", L"Both") ||
        !SetRegString(root, instance_key.c_str(), L"FriendlyName", kVcamFriendlyName) ||
        !SetRegString(root, instance_key.c_str(), L"CLSID", kClsidString)) {
        UnregisterUnderRoot(root);
        return E_ACCESSDENIED;
    }
    return S_OK;
}

void UnregisterUnderRoot(HKEY root) {
    using namespace ssrcam::vcam;
    std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    std::wstring instance_key =
        std::wstring(L"Software\\Classes\\CLSID\\{860BB310-5D01-11D0-BD3B-00A0C911CE86}\\Instance\\") +
        kClsidString;
    RegDeleteTreeW(root, instance_key.c_str());
    RegDeleteTreeW(root, clsid_key.c_str());
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (rclsid != ssrcam::vcam::CLSID_SSRCamVCam) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new SSRCamClassFactory();
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

extern "C" HRESULT __stdcall DllCanUnloadNow() {
    return (ssrcam::vcam::g_dll_ref_count.load() == 0) ? S_OK : S_FALSE;
}

extern "C" HRESULT __stdcall DllRegisterServer() {
    std::wstring dll_path(MAX_PATH, L'\0');
    while (true) {
        DWORD n = GetModuleFileNameW(g_module, dll_path.data(), static_cast<DWORD>(dll_path.size()));
        if (n == 0) {
            return HRESULT_FROM_WIN32(GetLastError());
        }
        if (n < dll_path.size()) {
            dll_path.resize(n);
            break;
        }
        if (dll_path.size() >= 32768) {
            return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
        }
        dll_path.resize(dll_path.size() * 2);
    }
    // Prefer HKLM when elevated; fall back to per-user HKCU so non-admin users work too.
    if (SUCCEEDED(RegisterUnderRoot(HKEY_LOCAL_MACHINE, dll_path.c_str()))) {
        return S_OK;
    }
    return RegisterUnderRoot(HKEY_CURRENT_USER, dll_path.c_str());
}

extern "C" HRESULT __stdcall DllUnregisterServer() {
    UnregisterUnderRoot(HKEY_LOCAL_MACHINE);
    UnregisterUnderRoot(HKEY_CURRENT_USER);
    return S_OK;
}
