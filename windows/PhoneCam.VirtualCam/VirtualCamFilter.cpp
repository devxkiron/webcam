#include "VirtualCamFilter.h"
#include <dvdmedia.h>
#include <algorithm>
#include <chrono>
#include <cstring>

namespace {

struct VideoPreset {
    int width;
    int height;
    int fps;
};

constexpr VideoPreset PRESETS[] = {
    { 1280, 720, 30 },
    { 1920, 1080, 30 },
    { 640, 480, 30 },
};

class CEnumPins : public IEnumPins {
public:
    CEnumPins(IPin* pin, ULONG pos = 0) : m_pin(pin), m_pos(pos) {
        if (m_pin) m_pin->AddRef();
        g_dllRefCount.fetch_add(1);
    }
    ~CEnumPins() {
        if (m_pin) m_pin->Release();
        g_dllRefCount.fetch_sub(1);
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IEnumPins) {
            *ppv = static_cast<IEnumPins*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(m_refCount.fetch_add(1) + 1); }
    STDMETHODIMP_(ULONG) Release() override {
        long res = m_refCount.fetch_sub(1) - 1;
        if (res == 0) delete this;
        return static_cast<ULONG>(res);
    }

    STDMETHODIMP Next(ULONG cPins, IPin** ppPins, ULONG* pcFetched) override {
        if (!ppPins) return E_POINTER;
        ULONG fetched = 0;
        if (cPins > 0 && m_pos == 0 && m_pin) {
            ppPins[0] = m_pin;
            m_pin->AddRef();
            m_pos = 1;
            fetched = 1;
        }
        if (pcFetched) *pcFetched = fetched;
        return (fetched == cPins) ? S_OK : S_FALSE;
    }

    STDMETHODIMP Skip(ULONG cPins) override {
        m_pos = std::min<ULONG>(1, m_pos + cPins);
        return (cPins == 0 || m_pos < 1) ? S_OK : S_FALSE;
    }

    STDMETHODIMP Reset() override {
        m_pos = 0;
        return S_OK;
    }

    STDMETHODIMP Clone(IEnumPins** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new (std::nothrow) CEnumPins(m_pin, m_pos);
        return *ppEnum ? S_OK : E_OUTOFMEMORY;
    }

private:
    std::atomic<long> m_refCount{1};
    IPin* m_pin;
    ULONG m_pos;
};

class CEnumMediaTypes : public IEnumMediaTypes {
public:
    CEnumMediaTypes(ULONG pos = 0) : m_pos(pos) {
        g_dllRefCount.fetch_add(1);
    }
    ~CEnumMediaTypes() {
        g_dllRefCount.fetch_sub(1);
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IEnumMediaTypes) {
            *ppv = static_cast<IEnumMediaTypes*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(m_refCount.fetch_add(1) + 1); }
    STDMETHODIMP_(ULONG) Release() override {
        long res = m_refCount.fetch_sub(1) - 1;
        if (res == 0) delete this;
        return static_cast<ULONG>(res);
    }

    STDMETHODIMP Next(ULONG cMediaTypes, AM_MEDIA_TYPE** ppMediaTypes, ULONG* pcFetched) override {
        if (!ppMediaTypes) return E_POINTER;
        constexpr ULONG count = static_cast<ULONG>(std::size(PRESETS));
        ULONG fetched = 0;
        while (fetched < cMediaTypes && m_pos < count) {
            const auto& p = PRESETS[m_pos++];
            ppMediaTypes[fetched++] = CVirtualCamPin::CreateMediaType(p.width, p.height, p.fps);
        }
        if (pcFetched) *pcFetched = fetched;
        return (fetched == cMediaTypes) ? S_OK : S_FALSE;
    }

    STDMETHODIMP Skip(ULONG cMediaTypes) override {
        constexpr ULONG count = static_cast<ULONG>(std::size(PRESETS));
        m_pos = std::min<ULONG>(count, m_pos + cMediaTypes);
        return (m_pos < count) ? S_OK : S_FALSE;
    }

    STDMETHODIMP Reset() override {
        m_pos = 0;
        return S_OK;
    }

    STDMETHODIMP Clone(IEnumMediaTypes** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new (std::nothrow) CEnumMediaTypes(m_pos);
        return *ppEnum ? S_OK : E_OUTOFMEMORY;
    }

private:
    std::atomic<long> m_refCount{1};
    ULONG m_pos;
};

} // namespace

// ---------------- CVirtualCamFilter ----------------

CVirtualCamFilter::CVirtualCamFilter() {
    g_dllRefCount.fetch_add(1);
    m_pin = new CVirtualCamPin(this);
}

CVirtualCamFilter::~CVirtualCamFilter() {
    delete m_pin;
    if (m_clock) m_clock->Release();
    g_dllRefCount.fetch_sub(1);
}

STDMETHODIMP CVirtualCamFilter::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IPersist || riid == IID_IMediaFilter || riid == IID_IBaseFilter) {
        *ppv = static_cast<IBaseFilter*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == IID_IAMFilterMiscFlags) {
        *ppv = static_cast<IAMFilterMiscFlags*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CVirtualCamFilter::AddRef() {
    return static_cast<ULONG>(m_refCount.fetch_add(1) + 1);
}

STDMETHODIMP_(ULONG) CVirtualCamFilter::Release() {
    long res = m_refCount.fetch_sub(1) - 1;
    if (res == 0) delete this;
    return static_cast<ULONG>(res);
}

STDMETHODIMP CVirtualCamFilter::GetClassID(CLSID* pClassID) {
    if (!pClassID) return E_POINTER;
    *pClassID = CLSID_PhoneCamVirtualCam;
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::Stop() {
    std::lock_guard<std::mutex> lock(m_lock);
    m_pin->StopStreaming();
    m_state = State_Stopped;
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::Pause() {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_state == State_Stopped) {
        m_pin->StartStreaming();
    }
    m_state = State_Paused;
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::Run(REFERENCE_TIME) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_state == State_Stopped) {
        m_pin->StartStreaming();
    }
    m_state = State_Running;
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::GetState(DWORD, FILTER_STATE* State) {
    if (!State) return E_POINTER;
    *State = m_state;
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::SetSyncSource(IReferenceClock* pClock) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_clock) m_clock->Release();
    m_clock = pClock;
    if (m_clock) m_clock->AddRef();
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::GetSyncSource(IReferenceClock** pClock) {
    if (!pClock) return E_POINTER;
    std::lock_guard<std::mutex> lock(m_lock);
    *pClock = m_clock;
    if (m_clock) m_clock->AddRef();
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::EnumPins(IEnumPins** ppEnum) {
    if (!ppEnum) return E_POINTER;
    *ppEnum = new (std::nothrow) CEnumPins(m_pin);
    return *ppEnum ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CVirtualCamFilter::FindPin(LPCWSTR Id, IPin** ppPin) {
    if (!ppPin || !Id) return E_POINTER;
    if (wcscmp(Id, L"Capture") == 0) {
        *ppPin = m_pin;
        m_pin->AddRef();
        return S_OK;
    }
    *ppPin = nullptr;
    return VFW_E_NOT_FOUND;
}

STDMETHODIMP CVirtualCamFilter::QueryFilterInfo(FILTER_INFO* pInfo) {
    if (!pInfo) return E_POINTER;
    wcsncpy_s(pInfo->achName, m_name, _TRUNCATE);
    pInfo->pGraph = m_graph;
    if (m_graph) m_graph->AddRef();
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName) {
    std::lock_guard<std::mutex> lock(m_lock);
    m_graph = pGraph;
    if (pName) wcsncpy_s(m_name, pName, _TRUNCATE);
    return S_OK;
}

STDMETHODIMP CVirtualCamFilter::QueryVendorInfo(LPWSTR* pVendorInfo) {
    if (!pVendorInfo) return E_POINTER;
    const wchar_t* vendor = L"PhoneCam";
    size_t bytes = (wcslen(vendor) + 1) * sizeof(wchar_t);
    *pVendorInfo = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (!*pVendorInfo) return E_OUTOFMEMORY;
    memcpy(*pVendorInfo, vendor, bytes);
    return S_OK;
}

STDMETHODIMP_(ULONG) CVirtualCamFilter::GetMiscFlags() {
    return AM_FILTER_MISC_FLAGS_IS_SOURCE;
}

// ---------------- CVirtualCamPin ----------------

CVirtualCamPin::CVirtualCamPin(CVirtualCamFilter* filter) : m_filter(filter) {
    m_currentMt = CreateMediaType(m_width, m_height, m_fps);
}

CVirtualCamPin::~CVirtualCamPin() {
    StopStreaming();
    Disconnect();
    if (m_currentMt) {
        FreeMediaType(m_currentMt);
        m_currentMt = nullptr;
    }
}

AM_MEDIA_TYPE* CVirtualCamPin::CreateMediaType(int width, int height, int fps) {
    auto* pmt = static_cast<AM_MEDIA_TYPE*>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
    if (!pmt) return nullptr;
    ZeroMemory(pmt, sizeof(AM_MEDIA_TYPE));

    auto* vih = static_cast<VIDEOINFOHEADER*>(CoTaskMemAlloc(sizeof(VIDEOINFOHEADER)));
    if (!vih) {
        CoTaskMemFree(pmt);
        return nullptr;
    }
    ZeroMemory(vih, sizeof(VIDEOINFOHEADER));

    DWORD frameBytes = static_cast<DWORD>(width) * static_cast<DWORD>(height) * 3;
    vih->AvgTimePerFrame = 10000000LL / fps;
    vih->dwBitRate = frameBytes * fps * 8;
    vih->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    vih->bmiHeader.biWidth = width;
    vih->bmiHeader.biHeight = height; // positive = bottom-up BGR24
    vih->bmiHeader.biPlanes = 1;
    vih->bmiHeader.biBitCount = 24;
    vih->bmiHeader.biCompression = BI_RGB;
    vih->bmiHeader.biSizeImage = frameBytes;

    pmt->majortype = MEDIATYPE_Video;
    pmt->subtype = MEDIASUBTYPE_RGB24;
    pmt->bFixedSizeSamples = TRUE;
    pmt->bTemporalCompression = FALSE;
    pmt->lSampleSize = frameBytes;
    pmt->formattype = FORMAT_VideoInfo;
    pmt->cbFormat = sizeof(VIDEOINFOHEADER);
    pmt->pbFormat = reinterpret_cast<BYTE*>(vih);
    return pmt;
}

void CVirtualCamPin::FreeMediaType(AM_MEDIA_TYPE* pmt, bool freeStruct) {
    if (!pmt) return;
    if (pmt->pbFormat) {
        CoTaskMemFree(pmt->pbFormat);
        pmt->pbFormat = nullptr;
    }
    if (pmt->pUnk) {
        pmt->pUnk->Release();
        pmt->pUnk = nullptr;
    }
    if (freeStruct) CoTaskMemFree(pmt);
}

STDMETHODIMP CVirtualCamPin::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IPin) {
        *ppv = static_cast<IPin*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == IID_IAMStreamConfig) {
        *ppv = static_cast<IAMStreamConfig*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == IID_IKsPropertySet) {
        *ppv = static_cast<IKsPropertySet*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CVirtualCamPin::AddRef() { return m_filter->AddRef(); }
STDMETHODIMP_(ULONG) CVirtualCamPin::Release() { return m_filter->Release(); }

STDMETHODIMP CVirtualCamPin::Connect(IPin* pReceivePin, const AM_MEDIA_TYPE* pmt) {
    if (!pReceivePin) return E_POINTER;
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_connectedPin) return VFW_E_ALREADY_CONNECTED;

    AM_MEDIA_TYPE* chosen = nullptr;
    if (pmt) {
        if (QueryAccept(pmt) != S_OK) return VFW_E_TYPE_NOT_ACCEPTED;
        auto* vih = reinterpret_cast<VIDEOINFOHEADER*>(pmt->pbFormat);
        int w = vih->bmiHeader.biWidth;
        int h = std::abs(vih->bmiHeader.biHeight);
        int f = vih->AvgTimePerFrame > 0 ? static_cast<int>(10000000LL / vih->AvgTimePerFrame) : 30;
        chosen = CreateMediaType(w, h, f);
    } else {
        auto* vih = reinterpret_cast<VIDEOINFOHEADER*>(m_currentMt->pbFormat);
        chosen = CreateMediaType(vih->bmiHeader.biWidth, std::abs(vih->bmiHeader.biHeight), m_fps);
    }

    HRESULT hr = pReceivePin->ReceiveConnection(this, chosen);
    if (FAILED(hr)) {
        FreeMediaType(chosen);
        return hr;
    }

    IMemInputPin* inputPin = nullptr;
    hr = pReceivePin->QueryInterface(IID_IMemInputPin, reinterpret_cast<void**>(&inputPin));
    if (FAILED(hr) || !inputPin) {
        pReceivePin->Disconnect();
        FreeMediaType(chosen);
        return VFW_E_NO_TRANSPORT;
    }

    IMemAllocator* allocator = nullptr;
    hr = inputPin->GetAllocator(&allocator);
    if (FAILED(hr) || !allocator) {
        hr = CoCreateInstance(CLSID_MemoryAllocator, nullptr, CLSCTX_INPROC_SERVER, IID_IMemAllocator, reinterpret_cast<void**>(&allocator));
    }
    if (SUCCEEDED(hr) && allocator) {
        ALLOCATOR_PROPERTIES req{}, actual{};
        req.cBuffers = 2;
        req.cbBuffer = static_cast<long>(chosen->lSampleSize);
        req.cbAlign = 1;
        allocator->SetProperties(&req, &actual);
        inputPin->NotifyAllocator(allocator, FALSE);
    }

    m_connectedPin = pReceivePin;
    m_connectedPin->AddRef();
    m_inputPin = inputPin;
    m_allocator = allocator;

    FreeMediaType(m_currentMt);
    m_currentMt = chosen;
    auto* vih = reinterpret_cast<VIDEOINFOHEADER*>(m_currentMt->pbFormat);
    m_width = vih->bmiHeader.biWidth;
    m_height = std::abs(vih->bmiHeader.biHeight);
    m_fps = vih->AvgTimePerFrame > 0 ? static_cast<int>(10000000LL / vih->AvgTimePerFrame) : 30;
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::ReceiveConnection(IPin*, const AM_MEDIA_TYPE*) {
    return E_UNEXPECTED; // Output pin
}

STDMETHODIMP CVirtualCamPin::Disconnect() {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_allocator) {
        m_allocator->Decommit();
        m_allocator->Release();
        m_allocator = nullptr;
    }
    if (m_inputPin) {
        m_inputPin->Release();
        m_inputPin = nullptr;
    }
    if (m_connectedPin) {
        m_connectedPin->Release();
        m_connectedPin = nullptr;
    }
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::ConnectedTo(IPin** pPin) {
    if (!pPin) return E_POINTER;
    std::lock_guard<std::mutex> lock(m_lock);
    *pPin = m_connectedPin;
    if (m_connectedPin) {
        m_connectedPin->AddRef();
        return S_OK;
    }
    return VFW_E_NOT_CONNECTED;
}

STDMETHODIMP CVirtualCamPin::ConnectionMediaType(AM_MEDIA_TYPE* pmt) {
    if (!pmt) return E_POINTER;
    std::lock_guard<std::mutex> lock(m_lock);
    if (!m_connectedPin) return VFW_E_NOT_CONNECTED;
    AM_MEDIA_TYPE* copy = CreateMediaType(m_width, m_height, m_fps);
    *pmt = *copy;
    CoTaskMemFree(copy);
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::QueryPinInfo(PIN_INFO* pInfo) {
    if (!pInfo) return E_POINTER;
    pInfo->pFilter = m_filter;
    if (m_filter) m_filter->AddRef();
    pInfo->dir = PINDIR_OUTPUT;
    wcsncpy_s(pInfo->achName, L"Capture", _TRUNCATE);
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::QueryDirection(PIN_DIRECTION* pPinDir) {
    if (!pPinDir) return E_POINTER;
    *pPinDir = PINDIR_OUTPUT;
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::QueryId(LPWSTR* Id) {
    if (!Id) return E_POINTER;
    const wchar_t* name = L"Capture";
    size_t bytes = (wcslen(name) + 1) * sizeof(wchar_t);
    *Id = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (!*Id) return E_OUTOFMEMORY;
    memcpy(*Id, name, bytes);
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::QueryAccept(const AM_MEDIA_TYPE* pmt) {
    if (!pmt) return E_POINTER;
    if (pmt->majortype != MEDIATYPE_Video || pmt->subtype != MEDIASUBTYPE_RGB24 || pmt->formattype != FORMAT_VideoInfo) {
        return S_FALSE;
    }
    if (!pmt->pbFormat || pmt->cbFormat < sizeof(VIDEOINFOHEADER)) return S_FALSE;
    auto* vih = reinterpret_cast<VIDEOINFOHEADER*>(pmt->pbFormat);
    if (vih->bmiHeader.biWidth <= 0 || vih->bmiHeader.biWidth > static_cast<LONG>(phonecam::MAX_WIDTH)) return S_FALSE;
    if (std::abs(vih->bmiHeader.biHeight) <= 0 || std::abs(vih->bmiHeader.biHeight) > static_cast<LONG>(phonecam::MAX_HEIGHT)) return S_FALSE;
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::EnumMediaTypes(IEnumMediaTypes** ppEnum) {
    if (!ppEnum) return E_POINTER;
    *ppEnum = new (std::nothrow) CEnumMediaTypes();
    return *ppEnum ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CVirtualCamPin::QueryInternalConnections(IPin**, ULONG*) { return E_NOTIMPL; }
STDMETHODIMP CVirtualCamPin::EndOfStream() { return E_UNEXPECTED; }
STDMETHODIMP CVirtualCamPin::BeginFlush() { return E_UNEXPECTED; }
STDMETHODIMP CVirtualCamPin::EndFlush() { return E_UNEXPECTED; }
STDMETHODIMP CVirtualCamPin::NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) { return S_OK; }

STDMETHODIMP CVirtualCamPin::SetFormat(AM_MEDIA_TYPE* pmt) {
    if (!pmt) return E_POINTER;
    if (QueryAccept(pmt) != S_OK) return VFW_E_INVALIDMEDIATYPE;
    auto* vih = reinterpret_cast<VIDEOINFOHEADER*>(pmt->pbFormat);
    m_width = vih->bmiHeader.biWidth;
    m_height = std::abs(vih->bmiHeader.biHeight);
    m_fps = vih->AvgTimePerFrame > 0 ? static_cast<int>(10000000LL / vih->AvgTimePerFrame) : 30;
    FreeMediaType(m_currentMt);
    m_currentMt = CreateMediaType(m_width, m_height, m_fps);
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::GetFormat(AM_MEDIA_TYPE** ppmt) {
    if (!ppmt) return E_POINTER;
    *ppmt = CreateMediaType(m_width, m_height, m_fps);
    return *ppmt ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CVirtualCamPin::GetNumberOfCapabilities(int* piCount, int* piSize) {
    if (!piCount || !piSize) return E_POINTER;
    *piCount = static_cast<int>(std::size(PRESETS));
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::GetStreamCaps(int iIndex, AM_MEDIA_TYPE** ppmt, BYTE* pSCC) {
    if (!ppmt || !pSCC) return E_POINTER;
    if (iIndex < 0 || iIndex >= static_cast<int>(std::size(PRESETS))) return S_FALSE;
    const auto& p = PRESETS[iIndex];
    *ppmt = CreateMediaType(p.width, p.height, p.fps);
    auto* caps = reinterpret_cast<VIDEO_STREAM_CONFIG_CAPS*>(pSCC);
    ZeroMemory(caps, sizeof(VIDEO_STREAM_CONFIG_CAPS));
    caps->guid = FORMAT_VideoInfo;
    caps->VideoStandard = AnalogVideo_None;
    caps->InputSize = { p.width, p.height };
    caps->MinCroppingSize = { p.width, p.height };
    caps->MaxCroppingSize = { p.width, p.height };
    caps->MinOutputSize = { p.width, p.height };
    caps->MaxOutputSize = { p.width, p.height };
    caps->MinFrameInterval = 10000000LL / 60;
    caps->MaxFrameInterval = 10000000LL / 15;
    caps->MinBitsPerSecond = p.width * p.height * 24 * 15;
    caps->MaxBitsPerSecond = p.width * p.height * 24 * 60;
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::Set(REFGUID, DWORD, LPVOID, DWORD, LPVOID, DWORD) { return E_NOTIMPL; }

STDMETHODIMP CVirtualCamPin::Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID, DWORD, LPVOID pPropData, DWORD cbPropData, DWORD* pcbReturned) {
    if (guidPropSet != AMPROPSETID_Pin || dwPropID != AMPROPERTY_PIN_CATEGORY) return E_PROP_SET_UNSUPPORTED;
    if (pcbReturned) *pcbReturned = sizeof(GUID);
    if (!pPropData) return S_OK;
    if (cbPropData < sizeof(GUID)) return E_UNEXPECTED;
    *reinterpret_cast<GUID*>(pPropData) = PIN_CATEGORY_CAPTURE;
    return S_OK;
}

STDMETHODIMP CVirtualCamPin::QuerySupported(REFGUID guidPropSet, DWORD dwPropID, DWORD* pTypeSupport) {
    if (guidPropSet != AMPROPSETID_Pin || dwPropID != AMPROPERTY_PIN_CATEGORY) return E_PROP_SET_UNSUPPORTED;
    if (pTypeSupport) *pTypeSupport = KSPROPERTY_SUPPORT_GET;
    return S_OK;
}

void CVirtualCamPin::StartStreaming() {
    if (m_streaming.exchange(true)) return;
    if (m_allocator) m_allocator->Commit();
    m_thread = std::thread(&CVirtualCamPin::StreamThreadProc, this);
}

void CVirtualCamPin::StopStreaming() {
    if (!m_streaming.exchange(false)) return;
    if (m_thread.joinable()) m_thread.join();
    if (m_allocator) m_allocator->Decommit();
    CloseSharedMemory();
}

void CVirtualCamPin::OpenSharedMemory() {
    if (m_pMapView) return;
    HANDLE hFile = CreateFileW(
        phonecam::SHARED_FILE_PATH,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (hFile != INVALID_HANDLE_VALUE) {
        m_hMapFile = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
        CloseHandle(hFile);
        if (m_hMapFile) {
            m_pMapView = MapViewOfFile(m_hMapFile, FILE_MAP_READ, 0, 0, phonecam::SHARED_TOTAL_SIZE);
        }
    }
}

void CVirtualCamPin::CloseSharedMemory() {
    if (m_pMapView) {
        UnmapViewOfFile(m_pMapView);
        m_pMapView = nullptr;
    }
    if (m_hMapFile) {
        CloseHandle(m_hMapFile);
        m_hMapFile = nullptr;
    }
}

void CVirtualCamPin::StreamThreadProc() {
    REFERENCE_TIME frameDuration = 10000000LL / m_fps;
    REFERENCE_TIME pts = 0;

    while (m_streaming.load()) {
        auto frameStart = std::chrono::steady_clock::now();

        if (!m_pMapView) OpenSharedMemory();

        if (m_allocator && m_inputPin) {
            IMediaSample* sample = nullptr;
            if (SUCCEEDED(m_allocator->GetBuffer(&sample, nullptr, nullptr, 0)) && sample) {
                BYTE* dst = nullptr;
                long dstSize = sample->GetSize();
                if (SUCCEEDED(sample->GetPointer(&dst)) && dst) {
                    long expectedBytes = m_width * m_height * 3;
                    bool copied = false;

                    if (m_pMapView) {
                        const auto* hdr = reinterpret_cast<const phonecam::SharedFrameHeader*>(m_pMapView);
                        if (hdr->magic == phonecam::SHARED_MAGIC && hdr->width > 0 && hdr->height > 0) {
                            const uint8_t* src = reinterpret_cast<const uint8_t*>(m_pMapView) + sizeof(phonecam::SharedFrameHeader);
                            if (static_cast<int>(hdr->width) == m_width && static_cast<int>(hdr->height) == m_height && dstSize >= expectedBytes) {
                                memcpy(dst, src, expectedBytes);
                                copied = true;
                            } else if (dstSize >= expectedBytes) {
                                // Nearest-neighbor scale to match negotiated pin resolution
                                for (int y = 0; y < m_height; ++y) {
                                    int sy = (y * static_cast<int>(hdr->height)) / m_height;
                                    const uint8_t* srcRow = src + sy * hdr->width * 3;
                                    uint8_t* dstRow = dst + y * m_width * 3;
                                    for (int x = 0; x < m_width; ++x) {
                                        int sx = (x * static_cast<int>(hdr->width)) / m_width;
                                        dstRow[x * 3 + 0] = srcRow[sx * 3 + 0];
                                        dstRow[x * 3 + 1] = srcRow[sx * 3 + 1];
                                        dstRow[x * 3 + 2] = srcRow[sx * 3 + 2];
                                    }
                                }
                                copied = true;
                            }
                        }
                    }

                    if (!copied && dstSize >= expectedBytes) {
                        memset(dst, 0x18, expectedBytes);
                    }

                    sample->SetActualDataLength(std::min<long>(dstSize, expectedBytes));
                    REFERENCE_TIME endPts = pts + frameDuration;
                    sample->SetTime(&pts, &endPts);
                    sample->SetSyncPoint(TRUE);
                    pts = endPts;

                    m_inputPin->Receive(sample);
                }
                sample->Release();
            }
        }

        auto target = frameStart + std::chrono::microseconds(1000000 / m_fps);
        std::this_thread::sleep_until(target);
    }
}
