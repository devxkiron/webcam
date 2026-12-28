#include <windows.h>
#include <dshow.h>
#include <olectl.h>
#include <atomic>
#include "VirtualCamFilter.h"

std::atomic<long> g_dllRefCount{0};
HMODULE g_hModule = nullptr;

class CClassFactory : public IClassFactory {
public:
    CClassFactory() { g_dllRefCount.fetch_add(1); }
    ~CClassFactory() { g_dllRefCount.fetch_sub(1); }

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
        auto* filter = new (std::nothrow) CVirtualCamFilter();
        if (!filter) return E_OUTOFMEMORY;
        HRESULT hr = filter->QueryInterface(riid, ppv);
        filter->Release();
        return hr;
    }

    STDMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) g_dllRefCount.fetch_add(1);
        else g_dllRefCount.fetch_sub(1);
        return S_OK;
    }

private:
    std::atomic<long> m_refCount{1};
};

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() {
    return g_dllRefCount.load() == 0 ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (rclsid != CLSID_PhoneCamVirtualCam) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) CClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

static HRESULT RegisterComClass(bool reg) {
    LPOLESTR clsidStr = nullptr;
    HRESULT hr = StringFromCLSID(CLSID_PhoneCamVirtualCam, &clsidStr);
    if (FAILED(hr)) return hr;

    wchar_t keyPath[256];
    wsprintfW(keyPath, L"CLSID\\%s", clsidStr);

    if (!reg) {
        RegDeleteTreeW(HKEY_CLASSES_ROOT, keyPath);
        CoTaskMemFree(clsidStr);
        return S_OK;
    }

    wchar_t dllPath[MAX_PATH];
    GetModuleFileNameW(g_hModule, dllPath, MAX_PATH);

    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, keyPath, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        const wchar_t* name = L"PhoneCam Virtual Camera";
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

STDAPI DllRegisterServer() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool shouldUninit = SUCCEEDED(hr);

    RegisterComClass(true);

    IFilterMapper2* mapper = nullptr;
    hr = CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER, IID_IFilterMapper2, reinterpret_cast<void**>(&mapper));
    if (SUCCEEDED(hr) && mapper) {
        REGFILTERPINS2 pinInfo{};
        pinInfo.dwFlags = REG_PINFLAG_B_OUTPUT;
        pinInfo.cInstances = 1;
        REGPINTYPES pinType{ &MEDIATYPE_Video, &MEDIASUBTYPE_RGB24 };
        pinInfo.nMediaTypes = 1;
        pinInfo.lpMediaType = &pinType;

        REGFILTER2 rf2{};
        rf2.dwVersion = 2;
        rf2.dwMerit = MERIT_DO_NOT_USE;
        rf2.cPins2 = 1;
        rf2.rgPins2 = &pinInfo;

        hr = mapper->RegisterFilter(
            CLSID_PhoneCamVirtualCam,
            L"PhoneCam Virtual Camera",
            nullptr,
            &CLSID_VideoInputDeviceCategory,
            L"PhoneCam Virtual Camera",
            &rf2
        );
        mapper->Release();
    }

    if (shouldUninit) CoUninitialize();
    return hr;
}

STDAPI DllUnregisterServer() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool shouldUninit = SUCCEEDED(hr);

    IFilterMapper2* mapper = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER, IID_IFilterMapper2, reinterpret_cast<void**>(&mapper))) && mapper) {
        mapper->UnregisterFilter(&CLSID_VideoInputDeviceCategory, L"PhoneCam Virtual Camera", CLSID_PhoneCamVirtualCam);
        mapper->Release();
    }

    RegisterComClass(false);

    if (shouldUninit) CoUninitialize();
    return S_OK;
}
