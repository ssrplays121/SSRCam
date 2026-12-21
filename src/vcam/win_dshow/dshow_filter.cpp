#include "dshow_filter.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace ssrcam::vcam {

std::atomic<LONG> g_dll_ref_count{0};

namespace {

constexpr int kSupportedWidths[] = {1920, 1280, 3840};
constexpr int kSupportedHeights[] = {1080, 720, 2160};
const GUID kSupportedSubtypes[] = {MEDIASUBTYPE_NV12, MEDIASUBTYPE_YUY2, MEDIASUBTYPE_RGB24};
constexpr int kNumResolutions = 3;
constexpr int kNumSubtypes = 3;

void FreeMediaTypeFields(AM_MEDIA_TYPE& mt) {
    if (mt.cbFormat != 0 && mt.pbFormat != nullptr) {
        CoTaskMemFree(mt.pbFormat);
        mt.cbFormat = 0;
        mt.pbFormat = nullptr;
    }
    if (mt.pUnk != nullptr) {
        mt.pUnk->Release();
        mt.pUnk = nullptr;
    }
}

HRESULT CopyMediaType(AM_MEDIA_TYPE* dst, const AM_MEDIA_TYPE* src) {
    if (!dst || !src) return E_POINTER;
    *dst = *src;
    if (src->cbFormat > 0 && src->pbFormat != nullptr) {
        dst->pbFormat = static_cast<BYTE*>(CoTaskMemAlloc(src->cbFormat));
        if (!dst->pbFormat) return E_OUTOFMEMORY;
        std::memcpy(dst->pbFormat, src->pbFormat, src->cbFormat);
    } else {
        dst->pbFormat = nullptr;
        dst->cbFormat = 0;
    }
    if (dst->pUnk) dst->pUnk->AddRef();
    return S_OK;
}

class EnumPinsImpl final : public IEnumPins {
public:
    explicit EnumPinsImpl(IPin* pin, ULONG pos = 0) : pin_(pin), pos_(pos) {
        if (pin_) pin_->AddRef();
    }
    ~EnumPinsImpl() {
        if (pin_) pin_->Release();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IEnumPins) {
            *ppv = static_cast<IEnumPins*>(this);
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
    HRESULT STDMETHODCALLTYPE Next(ULONG cPins, IPin** ppPins, ULONG* pcFetched) override {
        if (!ppPins) return E_POINTER;
        ULONG fetched = 0;
        if (cPins > 0 && pos_ == 0 && pin_) {
            ppPins[0] = pin_;
            pin_->AddRef();
            pos_ = 1;
            fetched = 1;
        }
        if (pcFetched) *pcFetched = fetched;
        return (fetched == cPins) ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG cPins) override {
        pos_ = std::min<ULONG>(1, pos_ + cPins);
        return (pos_ < 1) ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override {
        pos_ = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumPins** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new EnumPinsImpl(pin_, pos_);
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_count_{1};
    IPin* pin_;
    ULONG pos_;
};

class EnumMediaTypesImpl final : public IEnumMediaTypes {
public:
    explicit EnumMediaTypesImpl(ULONG pos = 0) : pos_(pos) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IEnumMediaTypes) {
            *ppv = static_cast<IEnumMediaTypes*>(this);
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
    HRESULT STDMETHODCALLTYPE Next(ULONG cMediaTypes, AM_MEDIA_TYPE** ppMediaTypes,
                                   ULONG* pcFetched) override {
        if (!ppMediaTypes) return E_POINTER;
        constexpr ULONG kTotal = kNumResolutions * kNumSubtypes;
        ULONG fetched = 0;
        while (fetched < cMediaTypes && pos_ < kTotal) {
            int sub_idx = static_cast<int>(pos_ / kNumResolutions);
            int res_idx = static_cast<int>(pos_ % kNumResolutions);
            auto* pmt = static_cast<AM_MEDIA_TYPE*>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
            if (!pmt) return E_OUTOFMEMORY;
            HRESULT hr = SSRCamOutputPin::FillMediaType(pmt, kSupportedSubtypes[sub_idx],
                                                        kSupportedWidths[res_idx],
                                                        kSupportedHeights[res_idx], 333333);
            if (FAILED(hr)) {
                CoTaskMemFree(pmt);
                return hr;
            }
            ppMediaTypes[fetched++] = pmt;
            ++pos_;
        }
        if (pcFetched) *pcFetched = fetched;
        return (fetched == cMediaTypes) ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG cMediaTypes) override {
        constexpr ULONG kTotal = kNumResolutions * kNumSubtypes;
        pos_ = std::min(kTotal, pos_ + cMediaTypes);
        return (pos_ < kTotal) ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override {
        pos_ = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumMediaTypes** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new EnumMediaTypesImpl(pos_);
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_count_{1};
    ULONG pos_;
};

void ConvertNv12ToYuy2(const uint8_t* nv12, int w, int h, uint8_t* yuy2) {
    const uint8_t* y_plane = nv12;
    const uint8_t* uv_plane = nv12 + static_cast<size_t>(w) * h;
    for (int row = 0; row < h; ++row) {
        const uint8_t* y_row = y_plane + static_cast<size_t>(row) * w;
        const uint8_t* uv_row = uv_plane + static_cast<size_t>(row / 2) * w;
        uint8_t* dst = yuy2 + static_cast<size_t>(row) * w * 2;
        for (int col = 0; col < w; col += 2) {
            dst[0] = y_row[col];
            dst[1] = uv_row[col];
            dst[2] = y_row[col + 1];
            dst[3] = uv_row[col + 1];
            dst += 4;
        }
    }
}

uint8_t ClampU8(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }

void ConvertNv12ToRgb24(const uint8_t* nv12, int w, int h, uint8_t* rgb24, bool top_down) {
    const uint8_t* y_plane = nv12;
    const uint8_t* uv_plane = nv12 + static_cast<size_t>(w) * h;
    const uint32_t stride = Rgb24Stride(w);
    for (int row = 0; row < h; ++row) {
        // DirectShow RGB24 is bottom-up when biHeight > 0 and top-down when < 0.
        const int src_row = top_down ? row : (h - 1 - row);
        const uint8_t* y_row = y_plane + static_cast<size_t>(src_row) * w;
        const uint8_t* uv_row = uv_plane + static_cast<size_t>(src_row / 2) * w;
        uint8_t* dst = rgb24 + static_cast<size_t>(row) * stride;
        for (int col = 0; col < w; ++col) {
            int y = y_row[col] - 16;
            int u = uv_row[(col & ~1)] - 128;
            int v = uv_row[(col & ~1) + 1] - 128;
            int c = 298 * y;
            dst[0] = ClampU8((c + 516 * u + 128) >> 8);           // B
            dst[1] = ClampU8((c - 100 * u - 208 * v + 128) >> 8); // G
            dst[2] = ClampU8((c + 409 * v + 128) >> 8);           // R
            dst += 3;
        }
        for (uint32_t pad = static_cast<uint32_t>(w) * 3u; pad < stride; ++pad) {
            rgb24[static_cast<size_t>(row) * stride + pad] = 0;
        }
    }
}

} // namespace

// --- SSRCamFilter ------------------------------------------------------------

SSRCamFilter::SSRCamFilter() {
    ++g_dll_ref_count;
    pin_ = new SSRCamOutputPin(this);
}

SSRCamFilter::~SSRCamFilter() {
    Stop();
    delete pin_;
    if (clock_) clock_->Release();
    --g_dll_ref_count;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IPersist || riid == IID_IMediaFilter ||
        riid == IID_IBaseFilter) {
        *ppv = static_cast<IBaseFilter*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE SSRCamFilter::AddRef() { return ++ref_count_; }

ULONG STDMETHODCALLTYPE SSRCamFilter::Release() {
    ULONG r = --ref_count_;
    if (r == 0) delete this;
    return r;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::GetClassID(CLSID* pClassID) {
    if (!pClassID) return E_POINTER;
    *pClassID = CLSID_SSRCamVCam;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::Stop() {
    bool need_stop = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (state_ != State_Stopped) {
            state_ = State_Stopped;
            need_stop = true;
        }
    }
    if (need_stop) {
        pin_->StopStreaming();
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::Pause() {
    bool need_stop = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (state_ == State_Running) {
            need_stop = true;
        }
        state_ = State_Paused;
    }
    if (need_stop) {
        pin_->StopStreaming();
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::Run(REFERENCE_TIME /*tStart*/) {
    std::lock_guard<std::mutex> lk(mu_);
    if (state_ != State_Running) {
        HRESULT hr = pin_->StartStreaming();
        if (FAILED(hr)) return hr;
        state_ = State_Running;
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::GetState(DWORD /*dwMilliSecsTimeout*/,
                                                 FILTER_STATE* State) {
    if (!State) return E_POINTER;
    *State = state_;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::SetSyncSource(IReferenceClock* pClock) {
    std::lock_guard<std::mutex> lk(mu_);
    if (clock_) clock_->Release();
    clock_ = pClock;
    if (clock_) clock_->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::GetSyncSource(IReferenceClock** pClock) {
    if (!pClock) return E_POINTER;
    std::lock_guard<std::mutex> lk(mu_);
    *pClock = clock_;
    if (clock_) clock_->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::EnumPins(IEnumPins** ppEnum) {
    if (!ppEnum) return E_POINTER;
    *ppEnum = new EnumPinsImpl(pin_);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::FindPin(LPCWSTR Id, IPin** ppPin) {
    if (!ppPin) return E_POINTER;
    if (Id && wcscmp(Id, L"Capture") == 0) {
        *ppPin = pin_;
        pin_->AddRef();
        return S_OK;
    }
    *ppPin = nullptr;
    return VFW_E_NOT_FOUND;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::QueryFilterInfo(FILTER_INFO* pInfo) {
    if (!pInfo) return E_POINTER;
    wcsncpy(pInfo->achName, name_, 127);
    pInfo->achName[127] = L'\0';
    pInfo->pGraph = graph_;
    if (graph_) graph_->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName) {
    std::lock_guard<std::mutex> lk(mu_);
    graph_ = pGraph;
    if (pName) {
        wcsncpy(name_, pName, 127);
        name_[127] = L'\0';
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamFilter::QueryVendorInfo(LPWSTR* pVendorInfo) {
    if (!pVendorInfo) return E_POINTER;
    constexpr WCHAR kVendor[] = L"SSRCam";
    *pVendorInfo = static_cast<LPWSTR>(CoTaskMemAlloc(sizeof(kVendor)));
    if (!*pVendorInfo) return E_OUTOFMEMORY;
    std::memcpy(*pVendorInfo, kVendor, sizeof(kVendor));
    return S_OK;
}

// --- SSRCamOutputPin ---------------------------------------------------------

SSRCamOutputPin::SSRCamOutputPin(SSRCamFilter* filter) : filter_(filter) {
    FillMediaType(&media_type_, MEDIASUBTYPE_NV12, width_, height_, frame_interval_);
}

SSRCamOutputPin::~SSRCamOutputPin() {
    StopStreaming();
    Disconnect();
    FreeMediaTypeFields(media_type_);
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::QueryInterface(REFIID riid, void** ppv) {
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

ULONG STDMETHODCALLTYPE SSRCamOutputPin::AddRef() { return filter_->AddRef(); }
ULONG STDMETHODCALLTYPE SSRCamOutputPin::Release() { return filter_->Release(); }

HRESULT SSRCamOutputPin::FillMediaType(AM_MEDIA_TYPE* pmt, const GUID& subtype, int width,
                                       int height, REFERENCE_TIME avg_time_per_frame) {
    if (!pmt) return E_POINTER;
    std::memset(pmt, 0, sizeof(AM_MEDIA_TYPE));

    auto* vih = static_cast<VIDEOINFOHEADER*>(CoTaskMemAlloc(sizeof(VIDEOINFOHEADER)));
    if (!vih) return E_OUTOFMEMORY;
    std::memset(vih, 0, sizeof(VIDEOINFOHEADER));

    WORD bpp = 12;
    DWORD compression = MAKEFOURCC('N', 'V', '1', '2');
    DWORD sample_size = static_cast<DWORD>(width * height * 3 / 2);

    if (subtype == MEDIASUBTYPE_YUY2) {
        bpp = 16;
        compression = MAKEFOURCC('Y', 'U', 'Y', '2');
        sample_size = static_cast<DWORD>(width * height * 2);
    } else if (subtype == MEDIASUBTYPE_RGB24) {
        bpp = 24;
        compression = BI_RGB;
        sample_size = Rgb24Stride(width) * static_cast<DWORD>(height);
    }

    vih->AvgTimePerFrame = avg_time_per_frame;
    vih->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    vih->bmiHeader.biWidth = width;
    vih->bmiHeader.biHeight = height;
    vih->bmiHeader.biPlanes = 1;
    vih->bmiHeader.biBitCount = bpp;
    vih->bmiHeader.biCompression = compression;
    vih->bmiHeader.biSizeImage = sample_size;

    pmt->majortype = MEDIATYPE_Video;
    pmt->subtype = subtype;
    pmt->bFixedSizeSamples = TRUE;
    pmt->bTemporalCompression = FALSE;
    pmt->lSampleSize = sample_size;
    pmt->formattype = FORMAT_VideoInfo;
    pmt->cbFormat = sizeof(VIDEOINFOHEADER);
    pmt->pbFormat = reinterpret_cast<BYTE*>(vih);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::Connect(IPin* pReceivePin, const AM_MEDIA_TYPE* pmt) {
    if (!pReceivePin) return E_POINTER;
    if (connected_pin_) return VFW_E_ALREADY_CONNECTED;

    AM_MEDIA_TYPE candidate{};
    HRESULT copy_hr = S_OK;
    if (pmt) {
        if (QueryAccept(pmt) != S_OK) return VFW_E_TYPE_NOT_ACCEPTED;
        copy_hr = CopyMediaType(&candidate, pmt);
    } else {
        copy_hr = CopyMediaType(&candidate, &media_type_);
    }
    if (FAILED(copy_hr)) return copy_hr;

    HRESULT hr = pReceivePin->ReceiveConnection(this, &candidate);
    if (FAILED(hr)) {
        FreeMediaTypeFields(candidate);
        return hr;
    }

    IMemInputPin* mem_pin = nullptr;
    hr = pReceivePin->QueryInterface(IID_IMemInputPin, reinterpret_cast<void**>(&mem_pin));
    if (FAILED(hr) || !mem_pin) {
        pReceivePin->Disconnect();
        FreeMediaTypeFields(candidate);
        return FAILED(hr) ? hr : E_NOINTERFACE;
    }

    IMemAllocator* alloc = nullptr;
    hr = mem_pin->GetAllocator(&alloc);
    if (FAILED(hr) || !alloc) {
        hr = CoCreateInstance(CLSID_MemoryAllocator, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IMemAllocator, reinterpret_cast<void**>(&alloc));
        if (FAILED(hr) || !alloc) {
            mem_pin->Release();
            pReceivePin->Disconnect();
            FreeMediaTypeFields(candidate);
            return hr;
        }
    }

    ALLOCATOR_PROPERTIES req{}, actual{};
    req.cBuffers = 2;
    req.cbBuffer = static_cast<long>(candidate.lSampleSize);
    req.cbAlign = 16;
    hr = alloc->SetProperties(&req, &actual);
    if (SUCCEEDED(hr)) hr = mem_pin->NotifyAllocator(alloc, FALSE);
    if (FAILED(hr)) {
        alloc->Release();
        mem_pin->Release();
        pReceivePin->Disconnect();
        FreeMediaTypeFields(candidate);
        return hr;
    }

    FreeMediaTypeFields(media_type_);
    media_type_ = candidate;
    if (candidate.pbFormat && candidate.cbFormat >= sizeof(VIDEOINFOHEADER)) {
        const auto* vih = reinterpret_cast<const VIDEOINFOHEADER*>(candidate.pbFormat);
        width_ = vih->bmiHeader.biWidth;
        height_ = std::abs(vih->bmiHeader.biHeight);
        rgb_top_down_ = (vih->bmiHeader.biHeight < 0);
        if (vih->AvgTimePerFrame > 0) frame_interval_ = vih->AvgTimePerFrame;
    }
    subtype_ = candidate.subtype;

    connected_pin_ = pReceivePin;
    connected_pin_->AddRef();
    mem_input_pin_ = mem_pin;
    allocator_ = alloc;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::ReceiveConnection(IPin* /*pConnector*/,
                                                             const AM_MEDIA_TYPE* /*pmt*/) {
    return E_UNEXPECTED;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::Disconnect() {
    StopStreaming();
    std::lock_guard<std::mutex> lk(filter_->mutex());
    if (!connected_pin_) return S_FALSE;
    if (allocator_) {
        allocator_->Decommit();
        allocator_->Release();
        allocator_ = nullptr;
    }
    if (mem_input_pin_) {
        mem_input_pin_->Release();
        mem_input_pin_ = nullptr;
    }
    connected_pin_->Release();
    connected_pin_ = nullptr;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::ConnectedTo(IPin** pPin) {
    if (!pPin) return E_POINTER;
    *pPin = connected_pin_;
    if (connected_pin_) {
        connected_pin_->AddRef();
        return S_OK;
    }
    return VFW_E_NOT_CONNECTED;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::ConnectionMediaType(AM_MEDIA_TYPE* pmt) {
    if (!pmt) return E_POINTER;
    if (!connected_pin_) return VFW_E_NOT_CONNECTED;
    return CopyMediaType(pmt, &media_type_);
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::QueryPinInfo(PIN_INFO* pInfo) {
    if (!pInfo) return E_POINTER;
    pInfo->pFilter = filter_;
    if (filter_) filter_->AddRef();
    pInfo->dir = PINDIR_OUTPUT;
    wcsncpy(pInfo->achName, L"Capture", 127);
    pInfo->achName[127] = L'\0';
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::QueryDirection(PIN_DIRECTION* pPinDir) {
    if (!pPinDir) return E_POINTER;
    *pPinDir = PINDIR_OUTPUT;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::QueryId(LPWSTR* Id) {
    if (!Id) return E_POINTER;
    constexpr WCHAR kId[] = L"Capture";
    *Id = static_cast<LPWSTR>(CoTaskMemAlloc(sizeof(kId)));
    if (!*Id) return E_OUTOFMEMORY;
    std::memcpy(*Id, kId, sizeof(kId));
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::QueryAccept(const AM_MEDIA_TYPE* pmt) {
    if (!pmt) return E_POINTER;
    if (pmt->majortype != MEDIATYPE_Video || pmt->formattype != FORMAT_VideoInfo ||
        !pmt->pbFormat || pmt->cbFormat < sizeof(VIDEOINFOHEADER)) {
        return S_FALSE;
    }
    if (pmt->subtype != MEDIASUBTYPE_NV12 && pmt->subtype != MEDIASUBTYPE_YUY2 &&
        pmt->subtype != MEDIASUBTYPE_RGB24) {
        return S_FALSE;
    }
    const auto* vih = reinterpret_cast<const VIDEOINFOHEADER*>(pmt->pbFormat);
    int w = vih->bmiHeader.biWidth;
    int h = std::abs(vih->bmiHeader.biHeight);
    if (!AreValidEvenDimensions(w, h)) {
        return S_FALSE;
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::EnumMediaTypes(IEnumMediaTypes** ppEnum) {
    if (!ppEnum) return E_POINTER;
    *ppEnum = new EnumMediaTypesImpl();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::QueryInternalConnections(IPin** /*apPin*/,
                                                                    ULONG* /*nPin*/) {
    return E_NOTIMPL;
}
HRESULT STDMETHODCALLTYPE SSRCamOutputPin::EndOfStream() { return S_OK; }
HRESULT STDMETHODCALLTYPE SSRCamOutputPin::BeginFlush() { return S_OK; }
HRESULT STDMETHODCALLTYPE SSRCamOutputPin::EndFlush() { return S_OK; }
HRESULT STDMETHODCALLTYPE SSRCamOutputPin::NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) {
    return S_OK;
}

// --- IAMStreamConfig ---------------------------------------------------------

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::SetFormat(AM_MEDIA_TYPE* pmt) {
    if (!pmt) return E_POINTER;
    if (QueryAccept(pmt) != S_OK) return VFW_E_INVALIDMEDIATYPE;
    std::lock_guard<std::mutex> lk(filter_->mutex());
    if (streaming_.load()) return VFW_E_NOT_STOPPED;
    AM_MEDIA_TYPE next{};
    HRESULT hr = CopyMediaType(&next, pmt);
    if (FAILED(hr)) return hr;
    FreeMediaTypeFields(media_type_);
    media_type_ = next;
    const auto* vih = reinterpret_cast<const VIDEOINFOHEADER*>(pmt->pbFormat);
    width_ = vih->bmiHeader.biWidth;
    height_ = std::abs(vih->bmiHeader.biHeight);
    rgb_top_down_ = (vih->bmiHeader.biHeight < 0);
    if (vih->AvgTimePerFrame > 0) frame_interval_ = vih->AvgTimePerFrame;
    subtype_ = pmt->subtype;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::GetFormat(AM_MEDIA_TYPE** ppmt) {
    if (!ppmt) return E_POINTER;
    *ppmt = static_cast<AM_MEDIA_TYPE*>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
    if (!*ppmt) return E_OUTOFMEMORY;
    return CopyMediaType(*ppmt, &media_type_);
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::GetNumberOfCapabilities(int* piCount, int* piSize) {
    if (!piCount || !piSize) return E_POINTER;
    *piCount = kNumResolutions * kNumSubtypes;
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::GetStreamCaps(int iIndex, AM_MEDIA_TYPE** ppmt,
                                                         BYTE* pSCC) {
    if (!ppmt || !pSCC) return E_POINTER;
    if (iIndex < 0 || iIndex >= kNumResolutions * kNumSubtypes) return S_FALSE;

    int sub_idx = iIndex / kNumResolutions;
    int res_idx = iIndex % kNumResolutions;
    int w = kSupportedWidths[res_idx];
    int h = kSupportedHeights[res_idx];

    *ppmt = static_cast<AM_MEDIA_TYPE*>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
    if (!*ppmt) return E_OUTOFMEMORY;
    HRESULT hr = FillMediaType(*ppmt, kSupportedSubtypes[sub_idx], w, h, 333333);
    if (FAILED(hr)) {
        CoTaskMemFree(*ppmt);
        *ppmt = nullptr;
        return hr;
    }

    auto* caps = reinterpret_cast<VIDEO_STREAM_CONFIG_CAPS*>(pSCC);
    std::memset(caps, 0, sizeof(VIDEO_STREAM_CONFIG_CAPS));
    caps->guid = FORMAT_VideoInfo;
    caps->VideoStandard = AnalogVideo_None;
    caps->InputSize = {w, h};
    caps->MinCroppingSize = {w, h};
    caps->MaxCroppingSize = {w, h};
    caps->CropGranularityX = 1;
    caps->CropGranularityY = 1;
    caps->MinOutputSize = {w, h};
    caps->MaxOutputSize = {w, h};
    caps->OutputGranularityX = 1;
    caps->OutputGranularityY = 1;
    caps->MinFrameInterval = 166666;  // 60 fps
    caps->MaxFrameInterval = 1000000; // 10 fps
    caps->MinBitsPerSecond =
        ClampBitsPerSecond(static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 12ULL * 10ULL);
    caps->MaxBitsPerSecond =
        ClampBitsPerSecond(static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 24ULL * 60ULL);
    return S_OK;
}

// --- IKsPropertySet ----------------------------------------------------------

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::Set(REFGUID, DWORD, LPVOID, DWORD, LPVOID, DWORD) {
    return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID, DWORD,
                                               LPVOID pPropData, DWORD cbPropData,
                                               DWORD* pcbReturned) {
    if (guidPropSet != AMPROPSETID_Pin || dwPropID != AMPROPERTY_PIN_CATEGORY) {
        return E_PROP_SET_UNSUPPORTED;
    }
    if (pcbReturned) *pcbReturned = sizeof(GUID);
    if (!pPropData) return S_OK;
    if (cbPropData < sizeof(GUID)) return E_UNEXPECTED;
    *reinterpret_cast<GUID*>(pPropData) = PIN_CATEGORY_CAPTURE;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SSRCamOutputPin::QuerySupported(REFGUID guidPropSet, DWORD dwPropID,
                                                          DWORD* pTypeSupport) {
    if (guidPropSet != AMPROPSETID_Pin || dwPropID != AMPROPERTY_PIN_CATEGORY) {
        return E_PROP_SET_UNSUPPORTED;
    }
    if (pTypeSupport) *pTypeSupport = KSPROPERTY_SUPPORT_GET;
    return S_OK;
}

// --- Streaming ---------------------------------------------------------------

HRESULT SSRCamOutputPin::StartStreaming() {
    if (streaming_.load()) return S_OK;
    if (stream_thread_.joinable()) stream_thread_.join();
    if (!connected_pin_ || !allocator_ || !mem_input_pin_) return VFW_E_NOT_CONNECTED;
    HRESULT hr = allocator_->Commit();
    if (FAILED(hr)) return hr;
    streaming_ = true;
    stream_thread_ = std::thread(&SSRCamOutputPin::StreamLoop, this);
    return S_OK;
}

void SSRCamOutputPin::StopStreaming() {
    streaming_ = false;
    if (stream_thread_.joinable()) stream_thread_.join();
    if (allocator_) allocator_->Decommit();
    if (shm_hdr_) {
        UnmapViewOfFile(shm_hdr_);
        shm_hdr_ = nullptr;
    }
    if (shm_handle_) {
        CloseHandle(shm_handle_);
        shm_handle_ = nullptr;
    }
}

bool SSRCamOutputPin::TryReadSharedFrame(std::vector<uint8_t>& nv12_out, int& out_w, int& out_h) {
    if (!shm_hdr_) {
        shm_handle_ = OpenFileMappingW(FILE_MAP_READ, FALSE, kSharedMemName);
        if (shm_handle_) {
            shm_hdr_ = static_cast<const VCamQueueHeader*>(
                MapViewOfFile(shm_handle_, FILE_MAP_READ, 0, 0, kTotalSharedMemBytes));
            if (!shm_hdr_) {
                CloseHandle(shm_handle_);
                shm_handle_ = nullptr;
            }
        }
    }
    if (!shm_hdr_) return false;
    const uint32_t state = shm_hdr_->state;
    MemoryBarrier();
    if (state != kQueueStateReady) return false;

    const auto* base = reinterpret_cast<const uint8_t*>(shm_hdr_);
    for (int attempt = 0; attempt < 3; ++attempt) {
        const uint32_t idx1 = shm_hdr_->write_idx;
        MemoryBarrier();
        if (idx1 == 0) return false;

        const uint32_t slot = (idx1 - 1u) % kSlotCount;
        const uint32_t offset = shm_hdr_->offsets[slot];
        if (offset < sizeof(VCamQueueHeader) ||
            offset > kTotalSharedMemBytes - kFrameHeaderBytes) {
            return false;
        }
        const auto* fhdr = reinterpret_cast<const VCamFrameHeader*>(base + offset);
        const uint32_t w = fhdr->width;
        const uint32_t h = fhdr->height;
        if (!ValidateSlotOffset(offset, w, h)) return false;

        const uint8_t* payload = reinterpret_cast<const uint8_t*>(fhdr) + kFrameHeaderBytes;
        const size_t nv12_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 3 / 2;
        nv12_out.resize(nv12_bytes);
        std::memcpy(nv12_out.data(), payload, nv12_bytes);

        MemoryBarrier();
        const uint32_t idx2 = shm_hdr_->write_idx;
        if (static_cast<uint32_t>(idx2 - idx1) < kSlotCount) {
            out_w = static_cast<int>(w);
            out_h = static_cast<int>(h);
            last_read_idx_ = idx1;
            return true;
        }
    }
    return false;
}

void SSRCamOutputPin::StreamLoop() {
    std::vector<uint8_t> nv12_buf;
    REFERENCE_TIME pts = 0;

    while (streaming_) {
        auto frame_start = std::chrono::steady_clock::now();

        IMediaSample* sample = nullptr;
        if (FAILED(allocator_->GetBuffer(&sample, nullptr, nullptr, 0)) || !sample) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }

        BYTE* dst = nullptr;
        if (FAILED(sample->GetPointer(&dst)) || !dst) {
            sample->Release();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        long dst_cap = sample->GetSize();
        if (dst_cap <= 0) {
            sample->Release();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }

        int src_w = width_;
        int src_h = height_;
        bool got_frame = TryReadSharedFrame(nv12_buf, src_w, src_h);

        if (!got_frame || src_w != width_ || src_h != height_) {
            // Standby black NV12 frame when SSRCam.exe is idle or resizing.
            size_t nv12_bytes = static_cast<size_t>(width_) * height_ * 3 / 2;
            nv12_buf.assign(nv12_bytes, 16);
            std::memset(nv12_buf.data() + static_cast<size_t>(width_) * height_, 128,
                        static_cast<size_t>(width_) * height_ / 2);
        }

        long actual_len = 0;
        if (subtype_ == MEDIASUBTYPE_NV12) {
            actual_len = std::min<long>(dst_cap, static_cast<long>(width_ * height_ * 3 / 2));
            std::memcpy(dst, nv12_buf.data(), static_cast<size_t>(actual_len));
        } else if (subtype_ == MEDIASUBTYPE_YUY2) {
            actual_len = std::min<long>(dst_cap, static_cast<long>(width_ * height_ * 2));
            if (dst_cap >= width_ * height_ * 2) {
                ConvertNv12ToYuy2(nv12_buf.data(), width_, height_, dst);
            }
        } else if (subtype_ == MEDIASUBTYPE_RGB24) {
            const long rgb_bytes =
                static_cast<long>(Rgb24Stride(width_) * static_cast<uint32_t>(height_));
            actual_len = std::min<long>(dst_cap, rgb_bytes);
            if (dst_cap >= rgb_bytes) {
                ConvertNv12ToRgb24(nv12_buf.data(), width_, height_, dst, rgb_top_down_);
            }
        }

        sample->SetActualDataLength(actual_len);
        REFERENCE_TIME end_pts = pts + frame_interval_;
        sample->SetTime(&pts, &end_pts);
        sample->SetSyncPoint(TRUE);
        pts = end_pts;

        mem_input_pin_->Receive(sample);
        sample->Release();

        auto target = std::chrono::microseconds(frame_interval_ / 10);
        auto elapsed = std::chrono::steady_clock::now() - frame_start;
        if (elapsed < target) {
            std::this_thread::sleep_for(target - elapsed);
        }
    }
}

} // namespace ssrcam::vcam
