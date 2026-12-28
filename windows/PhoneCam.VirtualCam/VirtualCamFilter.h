#pragma once

#include <windows.h>
#include <dshow.h>
#include <atomic>
#include <thread>
#include <mutex>
#include <vector>
#include "SharedFrame.h"

// {7E4B5A91-2D3F-4E8A-9C1B-6A7D8E9F0123}
static const GUID CLSID_PhoneCamVirtualCam =
{ 0x7e4b5a91, 0x2d3f, 0x4e8a, { 0x9c, 0x1b, 0x6a, 0x7d, 0x8e, 0x9f, 0x01, 0x23 } };

extern std::atomic<long> g_dllRefCount;

class CVirtualCamPin;

class CVirtualCamFilter : public IBaseFilter, public IAMFilterMiscFlags {
public:
    CVirtualCamFilter();
    virtual ~CVirtualCamFilter();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IPersist
    STDMETHODIMP GetClassID(CLSID* pClassID) override;

    // IMediaFilter
    STDMETHODIMP Stop() override;
    STDMETHODIMP Pause() override;
    STDMETHODIMP Run(REFERENCE_TIME tStart) override;
    STDMETHODIMP GetState(DWORD dwMilliSecsTimeout, FILTER_STATE* State) override;
    STDMETHODIMP SetSyncSource(IReferenceClock* pClock) override;
    STDMETHODIMP GetSyncSource(IReferenceClock** pClock) override;

    // IBaseFilter
    STDMETHODIMP EnumPins(IEnumPins** ppEnum) override;
    STDMETHODIMP FindPin(LPCWSTR Id, IPin** ppPin) override;
    STDMETHODIMP QueryFilterInfo(FILTER_INFO* pInfo) override;
    STDMETHODIMP JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName) override;
    STDMETHODIMP QueryVendorInfo(LPWSTR* pVendorInfo) override;

    // IAMFilterMiscFlags
    STDMETHODIMP_(ULONG) GetMiscFlags() override;

    IFilterGraph* GetGraph() const { return m_graph; }
    FILTER_STATE GetFilterState() const { return m_state; }

private:
    std::atomic<long> m_refCount{1};
    std::mutex m_lock;
    FILTER_STATE m_state = State_Stopped;
    IFilterGraph* m_graph = nullptr;
    IReferenceClock* m_clock = nullptr;
    WCHAR m_name[128] = L"PhoneCam Virtual Camera";
    CVirtualCamPin* m_pin = nullptr;
};

class CVirtualCamPin : public IPin, public IAMStreamConfig, public IKsPropertySet {
public:
    explicit CVirtualCamPin(CVirtualCamFilter* filter);
    virtual ~CVirtualCamPin();

    void StartStreaming();
    void StopStreaming();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IPin
    STDMETHODIMP Connect(IPin* pReceivePin, const AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP ReceiveConnection(IPin* pConnector, const AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP Disconnect() override;
    STDMETHODIMP ConnectedTo(IPin** pPin) override;
    STDMETHODIMP ConnectionMediaType(AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP QueryPinInfo(PIN_INFO* pInfo) override;
    STDMETHODIMP QueryDirection(PIN_DIRECTION* pPinDir) override;
    STDMETHODIMP QueryId(LPWSTR* Id) override;
    STDMETHODIMP QueryAccept(const AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP EnumMediaTypes(IEnumMediaTypes** ppEnum) override;
    STDMETHODIMP QueryInternalConnections(IPin** apPin, ULONG* nPin) override;
    STDMETHODIMP EndOfStream() override;
    STDMETHODIMP BeginFlush() override;
    STDMETHODIMP EndFlush() override;
    STDMETHODIMP NewSegment(REFERENCE_TIME tStart, REFERENCE_TIME tStop, double dRate) override;

    // IAMStreamConfig
    STDMETHODIMP SetFormat(AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP GetFormat(AM_MEDIA_TYPE** ppmt) override;
    STDMETHODIMP GetNumberOfCapabilities(int* piCount, int* piSize) override;
    STDMETHODIMP GetStreamCaps(int iIndex, AM_MEDIA_TYPE** ppmt, BYTE* pSCC) override;

    // IKsPropertySet
    STDMETHODIMP Set(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData, DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData) override;
    STDMETHODIMP Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData, DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData, DWORD* pcbReturned) override;
    STDMETHODIMP QuerySupported(REFGUID guidPropSet, DWORD dwPropID, DWORD* pTypeSupport) override;

    static AM_MEDIA_TYPE* CreateMediaType(int width, int height, int fps);
    static void FreeMediaType(AM_MEDIA_TYPE* pmt, bool freeStruct = true);

private:
    void StreamThreadProc();
    void OpenSharedMemory();
    void CloseSharedMemory();

    CVirtualCamFilter* m_filter;
    std::mutex m_lock;
    IPin* m_connectedPin = nullptr;
    IMemInputPin* m_inputPin = nullptr;
    IMemAllocator* m_allocator = nullptr;

    int m_width = 1280;
    int m_height = 720;
    int m_fps = 30;
    AM_MEDIA_TYPE* m_currentMt = nullptr;

    std::atomic<bool> m_streaming{false};
    std::thread m_thread;

    HANDLE m_hMapFile = nullptr;
    const void* m_pMapView = nullptr;
    uint64_t m_lastSeq = 0;
};
