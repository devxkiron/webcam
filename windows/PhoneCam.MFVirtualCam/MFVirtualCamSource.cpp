#include "MFVirtualCamSource.h"
#include <ks.h>
#include <ksmedia.h>
#include <chrono>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {
constexpr UINT32 STREAM_WIDTH = 1280;
constexpr UINT32 STREAM_HEIGHT = 720;
constexpr UINT32 STREAM_FPS = 30;
constexpr DWORD SAMPLE_BYTES = STREAM_WIDTH * STREAM_HEIGHT * 4;

ComPtr<IMFVirtualCamera> g_virtualCam;
std::mutex g_vcamLock;
} // namespace

extern "C" {

static void LogMF(const char*, ...) {}

__declspec(dllexport) HRESULT __stdcall PhoneCam_StartMFVirtualCam() {
    std::lock_guard<std::mutex> lock(g_vcamLock);
    if (g_virtualCam) return S_OK;

    MFStartup(MF_VERSION);

    LPOLESTR clsidStr = nullptr;
    HRESULT hr = StringFromCLSID(CLSID_PhoneCamMFSource, &clsidStr);
    if (FAILED(hr)) return hr;

    ComPtr<IMFVirtualCamera> vcam;
    hr = MFCreateVirtualCamera(
        MFVirtualCameraType_SoftwareCameraSource,
        MFVirtualCameraLifetime_Session,
        MFVirtualCameraAccess_CurrentUser,
        L"PhoneCam Camera",
        clsidStr,
        nullptr,
        0,
        &vcam
    );
    CoTaskMemFree(clsidStr);
    LogMF("MFCreateVirtualCamera hr=0x%08X", hr);

    if (FAILED(hr) || !vcam) return hr;

    hr = vcam->Start(nullptr);
    LogMF("vcam->Start hr=0x%08X", hr);
    if (FAILED(hr)) return hr;

    g_virtualCam = vcam;
    return S_OK;
}

__declspec(dllexport) void __stdcall PhoneCam_StopMFVirtualCam() {
    std::lock_guard<std::mutex> lock(g_vcamLock);
    if (g_virtualCam) {
        g_virtualCam->Stop();
        g_virtualCam->Shutdown();
        g_virtualCam.Reset();
    }
}

} // extern "C"

// ---------------- CMFVirtualCamActivate ----------------

CMFVirtualCamActivate::CMFVirtualCamActivate() {
    g_mfDllRefCount.fetch_add(1);
    MFCreateAttributes(&m_attrs, 4);
}

CMFVirtualCamActivate::~CMFVirtualCamActivate() {
    g_mfDllRefCount.fetch_sub(1);
}

STDMETHODIMP CMFVirtualCamActivate::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IMFAttributes || riid == IID_IMFActivate) {
        *ppv = static_cast<IMFActivate*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CMFVirtualCamActivate::AddRef() { return static_cast<ULONG>(m_refCount.fetch_add(1) + 1); }
STDMETHODIMP_(ULONG) CMFVirtualCamActivate::Release() {
    long res = m_refCount.fetch_sub(1) - 1;
    if (res == 0) delete this;
    return static_cast<ULONG>(res);
}

STDMETHODIMP CMFVirtualCamActivate::ActivateObject(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (!m_source) {
        auto* src = new (std::nothrow) CMFVirtualCamSource();
        if (!src) return E_OUTOFMEMORY;
        HRESULT hr = src->Initialize();
        if (FAILED(hr)) {
            src->Release();
            return hr;
        }
        m_source.Attach(src);
    }
    return m_source->QueryInterface(riid, ppv);
}

STDMETHODIMP CMFVirtualCamActivate::ShutdownObject() {
    if (m_source) {
        m_source->Shutdown();
        m_source.Reset();
    }
    return S_OK;
}

STDMETHODIMP CMFVirtualCamActivate::DetachObject() {
    m_source.Reset();
    return S_OK;
}

// ---------------- CMFVirtualCamSource ----------------

CMFVirtualCamSource::CMFVirtualCamSource() {
    g_mfDllRefCount.fetch_add(1);
}

CMFVirtualCamSource::~CMFVirtualCamSource() {
    Shutdown();
    if (m_stream) {
        m_stream->Release();
        m_stream = nullptr;
    }
    g_mfDllRefCount.fetch_sub(1);
}

HRESULT CMFVirtualCamSource::Initialize() {
    HRESULT hr = MFCreateEventQueue(&m_eventQueue);
    if (FAILED(hr)) return hr;

    hr = MFCreateAttributes(&m_sourceAttrs, 2);
    if (FAILED(hr)) return hr;

    hr = MFCreateAttributes(&m_streamAttrs, 2);
    if (FAILED(hr)) return hr;
    m_streamAttrs->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE);
    m_streamAttrs->SetUINT32(MF_DEVICESTREAM_STREAM_ID, 0);

    ComPtr<IMFMediaType> mt;
    hr = MFCreateMediaType(&mt);
    if (FAILED(hr)) return hr;
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    mt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    mt->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    mt->SetUINT32(MF_MT_DEFAULT_STRIDE, STREAM_WIDTH * 4);
    mt->SetUINT32(MF_MT_SAMPLE_SIZE, SAMPLE_BYTES);
    MFSetAttributeSize(mt.Get(), MF_MT_FRAME_SIZE, STREAM_WIDTH, STREAM_HEIGHT);
    MFSetAttributeRatio(mt.Get(), MF_MT_FRAME_RATE, STREAM_FPS, 1);
    MFSetAttributeRatio(mt.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    ComPtr<IMFStreamDescriptor> sd;
    IMFMediaType* types[] = { mt.Get() };
    hr = MFCreateStreamDescriptor(0, 1, types, &sd);
    if (FAILED(hr)) return hr;

    ComPtr<IMFMediaTypeHandler> handler;
    hr = sd->GetMediaTypeHandler(&handler);
    if (FAILED(hr)) return hr;
    hr = handler->SetCurrentMediaType(mt.Get());
    if (FAILED(hr)) return hr;

    IMFStreamDescriptor* sds[] = { sd.Get() };
    hr = MFCreatePresentationDescriptor(1, sds, &m_pd);
    if (FAILED(hr)) return hr;
    m_pd->SelectStream(0);

    m_stream = new (std::nothrow) CMFVirtualCamStream(this);
    if (!m_stream) return E_OUTOFMEMORY;
    return m_stream->Initialize(sd.Get());
}

STDMETHODIMP CMFVirtualCamSource::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IMFMediaEventGenerator || riid == IID_IMFMediaSource || riid == IID_IMFMediaSourceEx) {
        *ppv = static_cast<IMFMediaSourceEx*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == IID_IMFGetService) {
        *ppv = static_cast<IMFGetService*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == __uuidof(IKsControl)) {
        *ppv = static_cast<IKsControl*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == IID_IMFActivate || riid == IID_IMFAttributes) {
        auto* act = new (std::nothrow) CMFVirtualCamActivate();
        if (!act) {
            *ppv = nullptr;
            return E_OUTOFMEMORY;
        }
        HRESULT hr = act->QueryInterface(riid, ppv);
        act->Release();
        return hr;
    }
    *ppv = nullptr;
    LogMF("Source::QI miss: %08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
        riid.Data1, riid.Data2, riid.Data3,
        riid.Data4[0], riid.Data4[1], riid.Data4[2], riid.Data4[3],
        riid.Data4[4], riid.Data4[5], riid.Data4[6], riid.Data4[7]);
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CMFVirtualCamSource::AddRef() { return static_cast<ULONG>(m_refCount.fetch_add(1) + 1); }
STDMETHODIMP_(ULONG) CMFVirtualCamSource::Release() {
    long res = m_refCount.fetch_sub(1) - 1;
    if (res == 0) delete this;
    return static_cast<ULONG>(res);
}

STDMETHODIMP CMFVirtualCamSource::GetEvent(DWORD dwFlags, IMFMediaEvent** ppEvent) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->GetEvent(dwFlags, ppEvent);
}

STDMETHODIMP CMFVirtualCamSource::BeginGetEvent(IMFAsyncCallback* pCallback, IUnknown* punkState) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->BeginGetEvent(pCallback, punkState);
}

STDMETHODIMP CMFVirtualCamSource::EndGetEvent(IMFAsyncResult* pResult, IMFMediaEvent** ppEvent) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->EndGetEvent(pResult, ppEvent);
}

STDMETHODIMP CMFVirtualCamSource::QueueEvent(MediaEventType met, REFGUID guidExtendedType, HRESULT hrStatus, const PROPVARIANT* pvValue) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->QueueEventParamVar(met, guidExtendedType, hrStatus, pvValue);
}

STDMETHODIMP CMFVirtualCamSource::GetCharacteristics(DWORD* pdwCharacteristics) {
    if (!pdwCharacteristics) return E_POINTER;
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    *pdwCharacteristics = MFMEDIASOURCE_IS_LIVE;
    return S_OK;
}

STDMETHODIMP CMFVirtualCamSource::CreatePresentationDescriptor(IMFPresentationDescriptor** ppPresentationDescriptor) {
    if (!ppPresentationDescriptor) return E_POINTER;
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_pd->Clone(ppPresentationDescriptor);
}

STDMETHODIMP CMFVirtualCamSource::Start(IMFPresentationDescriptor*, const GUID*, const PROPVARIANT* pvarStartPosition) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;

    PROPVARIANT var;
    PropVariantInit(&var);
    if (pvarStartPosition) PropVariantCopy(&var, pvarStartPosition);

    m_eventQueue->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &var);
    PropVariantClear(&var);

    if (!m_started) {
        PROPVARIANT streamVar;
        PropVariantInit(&streamVar);
        streamVar.vt = VT_UNKNOWN;
        streamVar.punkVal = static_cast<IMFMediaStream*>(m_stream);
        streamVar.punkVal->AddRef();
        m_eventQueue->QueueEventParamVar(MENewStream, GUID_NULL, S_OK, &streamVar);
        PropVariantClear(&streamVar);
        m_started = true;
    } else {
        PROPVARIANT streamVar;
        PropVariantInit(&streamVar);
        streamVar.vt = VT_UNKNOWN;
        streamVar.punkVal = static_cast<IMFMediaStream*>(m_stream);
        streamVar.punkVal->AddRef();
        m_eventQueue->QueueEventParamVar(MEUpdatedStream, GUID_NULL, S_OK, &streamVar);
        PropVariantClear(&streamVar);
    }

    return m_stream->Start();
}

STDMETHODIMP CMFVirtualCamSource::Stop() {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    m_stream->Stop();
    return m_eventQueue->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
}

STDMETHODIMP CMFVirtualCamSource::Pause() {
    return MF_E_INVALID_STATE_TRANSITION;
}

STDMETHODIMP CMFVirtualCamSource::Shutdown() {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return S_OK;
    m_shutdown = true;
    if (m_stream) m_stream->Shutdown();
    if (m_eventQueue) m_eventQueue->Shutdown();
    return S_OK;
}

STDMETHODIMP CMFVirtualCamSource::GetSourceAttributes(IMFAttributes** ppAttributes) {
    if (!ppAttributes) return E_POINTER;
    *ppAttributes = m_sourceAttrs.Get();
    (*ppAttributes)->AddRef();
    return S_OK;
}

STDMETHODIMP CMFVirtualCamSource::GetStreamAttributes(DWORD, IMFAttributes** ppAttributes) {
    if (!ppAttributes) return E_POINTER;
    *ppAttributes = m_streamAttrs.Get();
    (*ppAttributes)->AddRef();
    return S_OK;
}

STDMETHODIMP CMFVirtualCamSource::SetD3DManager(IUnknown*) { return E_NOTIMPL; }
STDMETHODIMP CMFVirtualCamSource::GetService(REFGUID, REFIID, LPVOID*) { return MF_E_UNSUPPORTED_SERVICE; }

STDMETHODIMP CMFVirtualCamSource::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* BytesReturned) {
    if (BytesReturned) *BytesReturned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

STDMETHODIMP CMFVirtualCamSource::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* BytesReturned) {
    if (BytesReturned) *BytesReturned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

STDMETHODIMP CMFVirtualCamSource::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* BytesReturned) {
    if (BytesReturned) *BytesReturned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

// ---------------- CMFVirtualCamStream ----------------

CMFVirtualCamStream::CMFVirtualCamStream(CMFVirtualCamSource* source) : m_source(source) {}

CMFVirtualCamStream::~CMFVirtualCamStream() {
    Shutdown();
}

HRESULT CMFVirtualCamStream::Initialize(IMFStreamDescriptor* sd) {
    m_sd = sd;
    HRESULT hr = MFCreateEventQueue(&m_eventQueue);
    if (FAILED(hr)) return hr;
    m_worker = std::thread(&CMFVirtualCamStream::WorkerLoop, this);
    return S_OK;
}

HRESULT CMFVirtualCamStream::Start() {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    m_active = true;
    m_cv.notify_all();
    return m_eventQueue->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr);
}

HRESULT CMFVirtualCamStream::Stop() {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    m_active = false;
    while (!m_tokens.empty()) m_tokens.pop();
    m_cv.notify_all();
    return m_eventQueue->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
}

HRESULT CMFVirtualCamStream::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(m_lock);
        if (m_shutdown) return S_OK;
        m_shutdown = true;
        m_active = false;
        while (!m_tokens.empty()) m_tokens.pop();
        m_cv.notify_all();
    }
    if (m_worker.joinable()) m_worker.join();
    CloseSharedMemory();
    if (m_eventQueue) m_eventQueue->Shutdown();
    return S_OK;
}

STDMETHODIMP CMFVirtualCamStream::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IMFMediaEventGenerator || riid == IID_IMFMediaStream) {
        *ppv = static_cast<IMFMediaStream*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    LogMF("Source::QI miss: %08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
        riid.Data1, riid.Data2, riid.Data3,
        riid.Data4[0], riid.Data4[1], riid.Data4[2], riid.Data4[3],
        riid.Data4[4], riid.Data4[5], riid.Data4[6], riid.Data4[7]);
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CMFVirtualCamStream::AddRef() { return static_cast<ULONG>(m_refCount.fetch_add(1) + 1); }
STDMETHODIMP_(ULONG) CMFVirtualCamStream::Release() {
    long res = m_refCount.fetch_sub(1) - 1;
    if (res == 0) delete this;
    return static_cast<ULONG>(res);
}

STDMETHODIMP CMFVirtualCamStream::GetEvent(DWORD dwFlags, IMFMediaEvent** ppEvent) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->GetEvent(dwFlags, ppEvent);
}

STDMETHODIMP CMFVirtualCamStream::BeginGetEvent(IMFAsyncCallback* pCallback, IUnknown* punkState) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->BeginGetEvent(pCallback, punkState);
}

STDMETHODIMP CMFVirtualCamStream::EndGetEvent(IMFAsyncResult* pResult, IMFMediaEvent** ppEvent) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->EndGetEvent(pResult, ppEvent);
}

STDMETHODIMP CMFVirtualCamStream::QueueEvent(MediaEventType met, REFGUID guidExtendedType, HRESULT hrStatus, const PROPVARIANT* pvValue) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    return m_eventQueue->QueueEventParamVar(met, guidExtendedType, hrStatus, pvValue);
}

STDMETHODIMP CMFVirtualCamStream::GetMediaSource(IMFMediaSource** ppMediaSource) {
    if (!ppMediaSource) return E_POINTER;
    *ppMediaSource = m_source;
    (*ppMediaSource)->AddRef();
    return S_OK;
}

STDMETHODIMP CMFVirtualCamStream::GetStreamDescriptor(IMFStreamDescriptor** ppStreamDescriptor) {
    if (!ppStreamDescriptor) return E_POINTER;
    *ppStreamDescriptor = m_sd.Get();
    (*ppStreamDescriptor)->AddRef();
    return S_OK;
}

STDMETHODIMP CMFVirtualCamStream::RequestSample(IUnknown* pToken) {
    std::lock_guard<std::mutex> lock(m_lock);
    if (m_shutdown) return MF_E_SHUTDOWN;
    if (!m_active) return MF_E_INVALIDREQUEST;
    m_tokens.push(pToken);
    m_cv.notify_one();
    return S_OK;
}

void CMFVirtualCamStream::OpenSharedMemory() {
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

void CMFVirtualCamStream::CloseSharedMemory() {
    if (m_pMapView) {
        UnmapViewOfFile(m_pMapView);
        m_pMapView = nullptr;
    }
    if (m_hMapFile) {
        CloseHandle(m_hMapFile);
        m_hMapFile = nullptr;
    }
}

void CMFVirtualCamStream::WorkerLoop() {
    while (true) {
        ComPtr<IUnknown> token;
        {
            std::unique_lock<std::mutex> lock(m_lock);
            m_cv.wait(lock, [this] { return m_shutdown || (m_active && !m_tokens.empty()); });
            if (m_shutdown) break;
            token = m_tokens.front();
            m_tokens.pop();
        }
        auto start = std::chrono::steady_clock::now();
        ProduceSample(token.Get());
        std::this_thread::sleep_until(start + std::chrono::milliseconds(33));
    }
}

HRESULT CMFVirtualCamStream::ProduceSample(IUnknown* pToken) {
    if (!m_pMapView) OpenSharedMemory();

    ComPtr<IMFMediaBuffer> buf;
    HRESULT hr = MFCreateMemoryBuffer(SAMPLE_BYTES, &buf);
    if (FAILED(hr)) return hr;

    BYTE* dst = nullptr;
    hr = buf->Lock(&dst, nullptr, nullptr);
    if (FAILED(hr)) return hr;

    bool copied = false;
    if (m_pMapView) {
        const auto* hdr = reinterpret_cast<const phonecam::SharedFrameHeader*>(m_pMapView);
        if (hdr->magic == phonecam::SHARED_MAGIC && hdr->width > 0 && hdr->height > 0) {
            const uint8_t* src = reinterpret_cast<const uint8_t*>(m_pMapView) + sizeof(phonecam::SharedFrameHeader);
            // SharedFrame is bottom-up BGR24; MF RGB32 is top-down BGRA32
            for (UINT32 y = 0; y < STREAM_HEIGHT; ++y) {
                UINT32 sy = (y * hdr->height) / STREAM_HEIGHT;
                UINT32 srcY = hdr->height - 1 - sy;
                const uint8_t* srcRow = src + srcY * hdr->width * 3;
                uint8_t* dstRow = dst + y * STREAM_WIDTH * 4;
                for (UINT32 x = 0; x < STREAM_WIDTH; ++x) {
                    UINT32 sx = (x * hdr->width) / STREAM_WIDTH;
                    dstRow[x * 4 + 0] = srcRow[sx * 3 + 0];
                    dstRow[x * 4 + 1] = srcRow[sx * 3 + 1];
                    dstRow[x * 4 + 2] = srcRow[sx * 3 + 2];
                    dstRow[x * 4 + 3] = 255;
                }
            }
            copied = true;
        }
    }

    if (!copied) {
        memset(dst, 0x18, SAMPLE_BYTES);
    }

    buf->Unlock();
    buf->SetCurrentLength(SAMPLE_BYTES);

    ComPtr<IMFSample> sample;
    hr = MFCreateSample(&sample);
    if (FAILED(hr)) return hr;
    sample->AddBuffer(buf.Get());
    sample->SetSampleTime(MFGetSystemTime());
    sample->SetSampleDuration(10000000LL / STREAM_FPS);
    if (pToken) {
        sample->SetUnknown(MFSampleExtension_Token, pToken);
    }

    return m_eventQueue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
}
