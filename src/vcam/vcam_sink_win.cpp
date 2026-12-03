// Windows virtual camera output via OBS Studio's DirectShow Virtual Camera
// module (obs-virtualcam-module64.dll, CLSID {A3FCE0F5-3493-419F-958A-ABA1250EC20B}).
//
// The DirectShow filter (consumer) opens the named shared-memory section
// L"OBSVirtualCamVideo" using OBS's shared-memory-queue protocol: a 48-byte
// queue_header followed by 3 ring-buffer frame slots, each having a 32-byte
// frame_header + tightly packed NV12 planes.
#include "vcam_sink.h"

#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace scrcpycam {
namespace {

constexpr wchar_t kSharedMemName[] = L"OBSVirtualCamVideo";
constexpr wchar_t kVcamDllName[] = L"obs-virtualcam-module64.dll";
constexpr wchar_t kObsDefaultVcamDllPath[] =
    L"C:\\Program Files\\obs-studio\\data\\obs-plugins\\win-dshow\\obs-virtualcam-module64.dll";
constexpr wchar_t kObsVcamClsidRegPath[] =
    L"CLSID\\{A3FCE0F5-3493-419F-958A-ABA1250EC20B}\\InprocServer32";

constexpr uint32_t kQueueStateInvalid = 0;
constexpr uint32_t kQueueStateStarting = 1;
constexpr uint32_t kQueueStateReady = 2;
constexpr uint32_t kQueueStateStopping = 3;

constexpr uint32_t kFrameHeaderBytes = 32;
constexpr uint32_t kMaxSupportedWidth = 3840;
constexpr uint32_t kMaxSupportedHeight = 2160;
constexpr uint32_t kMaxSlotPayloadBytes = kMaxSupportedWidth * kMaxSupportedHeight * 3 / 2;
constexpr uint32_t kAlignedMaxSlotBytes = (kFrameHeaderBytes + kMaxSlotPayloadBytes + 31u) & ~31u;

#pragma pack(push, 8)
struct ObsQueueHeader {
    volatile uint32_t write_idx;
    volatile uint32_t read_idx;
    volatile uint32_t state;
    uint32_t offsets[3];
    uint32_t type; // 0 = video
    uint32_t cx;
    uint32_t cy;
    uint32_t reserved;
    uint64_t interval; // 100ns units
};
#pragma pack(pop)

static_assert(offsetof(ObsQueueHeader, write_idx) == 0x00, "ObsQueueHeader layout mismatch");
static_assert(offsetof(ObsQueueHeader, read_idx) == 0x04, "ObsQueueHeader layout mismatch");
static_assert(offsetof(ObsQueueHeader, state) == 0x08, "ObsQueueHeader layout mismatch");
static_assert(offsetof(ObsQueueHeader, offsets) == 0x0c, "ObsQueueHeader layout mismatch");
static_assert(offsetof(ObsQueueHeader, cx) == 0x1c, "ObsQueueHeader layout mismatch");
static_assert(offsetof(ObsQueueHeader, cy) == 0x20, "ObsQueueHeader layout mismatch");
static_assert(offsetof(ObsQueueHeader, interval) == 0x28, "ObsQueueHeader layout mismatch");
static_assert(sizeof(ObsQueueHeader) == 0x30, "ObsQueueHeader size mismatch");

bool IsVcamFilterRegistered() {
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CLASSES_ROOT, kObsVcamClsidRegPath, 0, KEY_READ, &key);
    if (rc != ERROR_SUCCESS) return false;
    wchar_t path[MAX_PATH] = {};
    DWORD sz = sizeof(path);
    DWORD type = 0;
    rc = RegQueryValueExW(key, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(path), &sz);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || path[0] == L'\0') return false;
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES;
}

bool TryRegisterVcamDll(HMODULE* out_dll, std::string* error) {
    HMODULE dll = LoadLibraryW(kVcamDllName);
    if (!dll) dll = LoadLibraryW(kObsDefaultVcamDllPath);
    if (!dll) {
        if (error) {
            *error = "OBS Virtual Camera filter not registered and obs-virtualcam-module64.dll "
                     "was not found (install OBS Studio or place DLL next to scrcpycam.exe)";
        }
        return false;
    }
    *out_dll = dll;
    using DllRegisterProc = HRESULT(STDAPICALLTYPE*)();
    FARPROC proc = GetProcAddress(dll, "DllRegisterServer");
    if (!proc) {
        if (error) *error = "obs-virtualcam-module64.dll missing DllRegisterServer";
        return false;
    }
    DllRegisterProc reg = nullptr;
    std::memcpy(&reg, &proc, sizeof(reg));
    HRESULT hr = reg();
    if (FAILED(hr)) {
        if (error) {
            *error = "OBS Virtual Camera registration failed (run once as Administrator or "
                     "run OBS VirtualCam install script)";
        }
        return false;
    }
    return true;
}

void WriteBlackNv12(uint8_t* dst, int w, int h) {
    size_t y_bytes = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::memset(dst, 16, y_bytes);
    std::memset(dst + y_bytes, 128, y_bytes / 2);
}

class WinVCamSink : public VCamSink {
public:
    ~WinVCamSink() override { Shutdown(); }

    bool EnsureReady(std::string* error, int width_hint, int height_hint, int fps_hint) override {
        std::lock_guard<std::mutex> lk(mu_);
        if (ready_) return true;

        if (!IsVcamFilterRegistered()) {
            if (!TryRegisterVcamDll(&dll_, error)) {
                return false;
            }
        }

        const size_t total_size = sizeof(ObsQueueHeader) + static_cast<size_t>(kAlignedMaxSlotBytes) * 3;
        map_handle_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                         static_cast<DWORD>(total_size), kSharedMemName);
        if (!map_handle_) {
            if (error) *error = "CreateFileMappingW(OBSVirtualCamVideo) failed";
            return false;
        }
        view_ = MapViewOfFile(map_handle_, FILE_MAP_ALL_ACCESS, 0, 0, total_size);
        if (!view_) {
            CloseHandle(map_handle_);
            map_handle_ = nullptr;
            if (error) *error = "MapViewOfFile(OBSVirtualCamVideo) failed";
            return false;
        }

        int init_w = (width_hint > 0 && width_hint <= static_cast<int>(kMaxSupportedWidth))
                         ? width_hint
                         : 1920;
        int init_h = (height_hint > 0 && height_hint <= static_cast<int>(kMaxSupportedHeight))
                         ? height_hint
                         : 1080;
        int init_fps = fps_hint > 0 ? fps_hint : 30;
        interval_100ns_ = 10000000ULL / static_cast<uint64_t>(init_fps);

        auto* qh = reinterpret_cast<ObsQueueHeader*>(view_);
        std::memset(qh, 0, sizeof(*qh));
        for (uint32_t i = 0; i < 3; ++i) {
            qh->offsets[i] = static_cast<uint32_t>(sizeof(ObsQueueHeader)) + i * kAlignedMaxSlotBytes;
        }
        qh->type = 0;
        qh->cx = static_cast<uint32_t>(init_w);
        qh->cy = static_cast<uint32_t>(init_h);
        qh->interval = interval_100ns_;
        qh->write_idx = 1;
        qh->read_idx = 1;
        for (uint32_t i = 0; i < 3; ++i) {
            uint8_t* slot_base = reinterpret_cast<uint8_t*>(view_) + qh->offsets[i];
            std::memset(slot_base, 0, kFrameHeaderBytes);
            WriteBlackNv12(slot_base + kFrameHeaderBytes, init_w, init_h);
        }
        MemoryBarrier();
        qh->state = kQueueStateReady;

        cur_w_ = init_w;
        cur_h_ = init_h;
        frame_idx_ = 1;
        ready_ = true;
        return true;
    }

    bool PushFrame(const VideoFrameView& frame) override {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ready_ || !view_) return false;
        if (frame.width <= 0 || frame.height <= 0 || !frame.y_plane || !frame.uv_plane) {
            return false;
        }
        if (static_cast<uint32_t>(frame.width) > kMaxSupportedWidth ||
            static_cast<uint32_t>(frame.height) > kMaxSupportedHeight) {
            return false;
        }

        auto* qh = reinterpret_cast<ObsQueueHeader*>(view_);
        if (frame.width != cur_w_ || frame.height != cur_h_) {
            // Tell any active OBS Virtual Camera reader to reopen with the new geometry.
            qh->state = kQueueStateStopping;
            MemoryBarrier();
            Sleep(40);
            cur_w_ = frame.width;
            cur_h_ = frame.height;
            qh->cx = static_cast<uint32_t>(cur_w_);
            qh->cy = static_cast<uint32_t>(cur_h_);
            qh->interval = interval_100ns_;
        }

        uint32_t next_idx = ++frame_idx_;
        uint32_t slot = next_idx % 3;
        qh->write_idx = next_idx;

        uint8_t* slot_base = reinterpret_cast<uint8_t*>(view_) + qh->offsets[slot];
        uint64_t ts_100ns = frame.pts_us > 0 ? static_cast<uint64_t>(frame.pts_us) * 10ULL : 0ULL;
        std::memcpy(slot_base, &ts_100ns, sizeof(ts_100ns));

        uint8_t* y_dst = slot_base + kFrameHeaderBytes;
        for (int row = 0; row < frame.height; ++row) {
            std::memcpy(y_dst + static_cast<size_t>(row) * frame.width,
                        frame.y_plane + static_cast<size_t>(row) * frame.y_linesize,
                        static_cast<size_t>(frame.width));
        }
        uint8_t* uv_dst = y_dst + static_cast<size_t>(frame.width) * frame.height;
        for (int row = 0; row < frame.height / 2; ++row) {
            std::memcpy(uv_dst + static_cast<size_t>(row) * frame.width,
                        frame.uv_plane + static_cast<size_t>(row) * frame.uv_linesize,
                        static_cast<size_t>(frame.width));
        }

        MemoryBarrier();
        qh->read_idx = next_idx;
        if (qh->state != kQueueStateReady) {
            qh->state = kQueueStateReady;
        }
        return true;
    }

    void Shutdown() override {
        std::lock_guard<std::mutex> lk(mu_);
        if (view_) {
            auto* qh = reinterpret_cast<ObsQueueHeader*>(view_);
            qh->state = kQueueStateStopping;
            MemoryBarrier();
            Sleep(40);
            qh->state = kQueueStateInvalid;
            UnmapViewOfFile(view_);
            view_ = nullptr;
        }
        if (map_handle_) {
            CloseHandle(map_handle_);
            map_handle_ = nullptr;
        }
        if (dll_) {
            FreeLibrary(dll_);
            dll_ = nullptr;
        }
        cur_w_ = 0;
        cur_h_ = 0;
        frame_idx_ = 0;
        ready_ = false;
    }

private:
    std::mutex mu_;
    HMODULE dll_ = nullptr;
    HANDLE map_handle_ = nullptr;
    void* view_ = nullptr;
    int cur_w_ = 0;
    int cur_h_ = 0;
    uint64_t interval_100ns_ = 10000000ULL / 30ULL;
    uint32_t frame_idx_ = 0;
    bool ready_ = false;
};

} // namespace

std::unique_ptr<VCamSink> VCamSink::Create() { return std::make_unique<WinVCamSink>(); }

} // namespace scrcpycam
