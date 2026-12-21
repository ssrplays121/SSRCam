#pragma once
#include <windows.h>
#include <dshow.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "vcam_shared_mem.h"

namespace ssrcam::vcam {

// {8D4F6A21-3B9C-4E12-9A45-7C1D8E2F3A01}
inline constexpr CLSID CLSID_SSRCamVCam = {
    0x8D4F6A21, 0x3B9C, 0x4E12, {0x9A, 0x45, 0x7C, 0x1D, 0x8E, 0x2F, 0x3A, 0x01}};

extern std::atomic<LONG> g_dll_ref_count;

class SSRCamOutputPin;

class SSRCamFilter final : public IBaseFilter {
public:
    SSRCamFilter();
    ~SSRCamFilter();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IPersist
    HRESULT STDMETHODCALLTYPE GetClassID(CLSID* pClassID) override;

    // IMediaFilter
    HRESULT STDMETHODCALLTYPE Stop() override;
    HRESULT STDMETHODCALLTYPE Pause() override;
    HRESULT STDMETHODCALLTYPE Run(REFERENCE_TIME tStart) override;
    HRESULT STDMETHODCALLTYPE GetState(DWORD dwMilliSecsTimeout, FILTER_STATE* State) override;
    HRESULT STDMETHODCALLTYPE SetSyncSource(IReferenceClock* pClock) override;
    HRESULT STDMETHODCALLTYPE GetSyncSource(IReferenceClock** pClock) override;

    // IBaseFilter
    HRESULT STDMETHODCALLTYPE EnumPins(IEnumPins** ppEnum) override;
    HRESULT STDMETHODCALLTYPE FindPin(LPCWSTR Id, IPin** ppPin) override;
    HRESULT STDMETHODCALLTYPE QueryFilterInfo(FILTER_INFO* pInfo) override;
    HRESULT STDMETHODCALLTYPE JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName) override;
    HRESULT STDMETHODCALLTYPE QueryVendorInfo(LPWSTR* pVendorInfo) override;

    FILTER_STATE state() const { return state_; }
    std::mutex& mutex() { return mu_; }

private:
    std::atomic<ULONG> ref_count_{1};
    std::mutex mu_;
    FILTER_STATE state_ = State_Stopped;
    IFilterGraph* graph_ = nullptr;
    IReferenceClock* clock_ = nullptr;
    WCHAR name_[128] = L"SSRCam Camera";
    SSRCamOutputPin* pin_ = nullptr;
};

class SSRCamOutputPin final : public IPin, public IAMStreamConfig, public IKsPropertySet {
public:
    explicit SSRCamOutputPin(SSRCamFilter* filter);
    ~SSRCamOutputPin();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IPin
    HRESULT STDMETHODCALLTYPE Connect(IPin* pReceivePin, const AM_MEDIA_TYPE* pmt) override;
    HRESULT STDMETHODCALLTYPE ReceiveConnection(IPin* pConnector,
                                                const AM_MEDIA_TYPE* pmt) override;
    HRESULT STDMETHODCALLTYPE Disconnect() override;
    HRESULT STDMETHODCALLTYPE ConnectedTo(IPin** pPin) override;
    HRESULT STDMETHODCALLTYPE ConnectionMediaType(AM_MEDIA_TYPE* pmt) override;
    HRESULT STDMETHODCALLTYPE QueryPinInfo(PIN_INFO* pInfo) override;
    HRESULT STDMETHODCALLTYPE QueryDirection(PIN_DIRECTION* pPinDir) override;
    HRESULT STDMETHODCALLTYPE QueryId(LPWSTR* Id) override;
    HRESULT STDMETHODCALLTYPE QueryAccept(const AM_MEDIA_TYPE* pmt) override;
    HRESULT STDMETHODCALLTYPE EnumMediaTypes(IEnumMediaTypes** ppEnum) override;
    HRESULT STDMETHODCALLTYPE QueryInternalConnections(IPin** apPin, ULONG* nPin) override;
    HRESULT STDMETHODCALLTYPE EndOfStream() override;
    HRESULT STDMETHODCALLTYPE BeginFlush() override;
    HRESULT STDMETHODCALLTYPE EndFlush() override;
    HRESULT STDMETHODCALLTYPE NewSegment(REFERENCE_TIME tStart, REFERENCE_TIME tStop,
                                         double dRate) override;

    // IAMStreamConfig
    HRESULT STDMETHODCALLTYPE SetFormat(AM_MEDIA_TYPE* pmt) override;
    HRESULT STDMETHODCALLTYPE GetFormat(AM_MEDIA_TYPE** ppmt) override;
    HRESULT STDMETHODCALLTYPE GetNumberOfCapabilities(int* piCount, int* piSize) override;
    HRESULT STDMETHODCALLTYPE GetStreamCaps(int iIndex, AM_MEDIA_TYPE** ppmt,
                                            BYTE* pSCC) override;

    // IKsPropertySet
    HRESULT STDMETHODCALLTYPE Set(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData,
                                  DWORD cbInstanceData, LPVOID pPropData,
                                  DWORD cbPropData) override;
    HRESULT STDMETHODCALLTYPE Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData,
                                  DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData,
                                  DWORD* pcbReturned) override;
    HRESULT STDMETHODCALLTYPE QuerySupported(REFGUID guidPropSet, DWORD dwPropID,
                                             DWORD* pTypeSupport) override;

    HRESULT StartStreaming();
    void StopStreaming();

    static HRESULT FillMediaType(AM_MEDIA_TYPE* pmt, const GUID& subtype, int width, int height,
                                 REFERENCE_TIME avg_time_per_frame);

private:
    void StreamLoop();
    bool TryReadSharedFrame(std::vector<uint8_t>& nv12_out, int& out_w, int& out_h);

    SSRCamFilter* filter_;
    IPin* connected_pin_ = nullptr;
    IMemInputPin* mem_input_pin_ = nullptr;
    IMemAllocator* allocator_ = nullptr;
    AM_MEDIA_TYPE media_type_{};
    int width_ = 1280;
    int height_ = 720;
    bool rgb_top_down_ = false;
    REFERENCE_TIME frame_interval_ = 333333; // 30 fps
    GUID subtype_ = MEDIASUBTYPE_NV12;

    std::atomic<bool> streaming_{false};
    std::thread stream_thread_;
    HANDLE shm_handle_ = nullptr;
    const VCamQueueHeader* shm_hdr_ = nullptr;
    uint32_t last_read_idx_ = 0;
};

} // namespace ssrcam::vcam
