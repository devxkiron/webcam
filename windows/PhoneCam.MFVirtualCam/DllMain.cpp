#include <windows.h>
#include <mfapi.h>
#include <olectl.h>
#include <atomic>
#include "MFVirtualCamSource.h"

std::atomic<long> g_mfDllRefCount{0};
HMODULE g_mfModule = nullptr;

class CMFClassFactory : public IClassFactory {
public:
    CMFClassFactory() { g_mfDllRefCount.fetch_add(1); }
    ~CMFClassFactory() { g_mfDllRefCount.fetch_sub(1); }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(m_refCount.fetch_add(1) + 1);
    }

    STDMETHODIMP_(ULONG) Release() override {
        long res = m_refCount.fetch_sub(1) - 1;
        if (res == 0) delete this;
        return static_cast<ULONG>(res);
    }

    STDMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        auto* source = new (std::nothrow) CMFVirtualCamSource();
        if (!source) return E_OUTOFMEMORY;
        HRESULT hr = source->Initialize();
        if (SUCCEEDED(hr)) {
            hr = source->QueryInterface(riid, ppv);
        }
        source->Release();
        return hr;
    }

    STDMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) g_mfDllRefCount.fetch_add(1);
        else g_mfDllRefCount.fetch_sub(1);
        return S_OK;
    }

private:
    std::atomic<long> m_refCount{1};
};

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_mfModule = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() {
    return g_mfDllRefCount.load() == 0 ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (rclsid != CLSID_PhoneCamMFSource) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) CMFClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllRegisterServer() {
    LPOLESTR clsidStr = nullptr;
    HRESULT hr = StringFromCLSID(CLSID_PhoneCamMFSource, &clsidStr);
    if (FAILED(hr)) return hr;

    wchar_t keyPath[256];
    wsprintfW(keyPath, L"CLSID\\%s", clsidStr);

    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(g_mfModule, dllPath, MAX_PATH);

    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, keyPath, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        const wchar_t* name = L"PhoneCam Media Foundation Source";
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(name), static_cast<DWORD>((wcslen(name) + 1) * sizeof(wchar_t)));

        HKEY hInproc = nullptr;
        if (RegCreateKeyExW(hKey, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &hInproc, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(hInproc, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(dllPath), static_cast<DWORD>((wcslen(dllPath) + 1) * sizeof(wchar_t)));
            const wchar_t* model = L"Both";
            RegSetValueExW(hInproc, L"ThreadingModel", 0, REG_SZ, reinterpret_cast<const BYTE*>(model), static_cast<DWORD>((wcslen(model) + 1) * sizeof(wchar_t)));
            RegCloseKey(hInproc);
        }
        RegCloseKey(hKey);
    }

    CoTaskMemFree(clsidStr);
    return S_OK;
}

STDAPI DllUnregisterServer() {
    LPOLESTR clsidStr = nullptr;
    HRESULT hr = StringFromCLSID(CLSID_PhoneCamMFSource, &clsidStr);
    if (FAILED(hr)) return hr;

    wchar_t keyPath[256];
    wsprintfW(keyPath, L"CLSID\\%s", clsidStr);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, keyPath);
    CoTaskMemFree(clsidStr);
    return S_OK;
}
