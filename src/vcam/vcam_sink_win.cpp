// Windows virtual camera output via SSRCam's standalone DirectShow Capture
// Source Filter (ssrcam_vcam.dll -> "SSRCam Camera").
#include "vcam_sink.h"
#include "win_dshow/vcam_shared_mem.h"

#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

namespace ssrcam {
namespace {

bool IsVcamFilterRegistered() {
    std::wstring reg_path = std::wstring(L"CLSID\\") + vcam::kClsidString + L"\\InprocServer32";
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CLASSES_ROOT, reg_path.c_str(), 0, KEY_READ, &key);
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
    HMODULE dll = LoadLibraryW(vcam::kVcamDllName);
    if (!dll) {
        if (error) {
            *error = "ssrcam_vcam.dll was not found next to SSRCam.exe";
        }
        return false;
    }
    *out_dll = dll;
    using DllRegisterProc = HRESULT(STDAPICALLTYPE*)();
    FARPROC proc = GetProcAddress(dll, "DllRegisterServer");
    if (!proc) {
        if (error) *error = "ssrcam_vcam.dll missing DllRegisterServer";
        return false;
    }
    HRESULT hr = reinterpret_cast<DllRegisterProc>(reinterpret_cast<void*>(proc))();
    if (FAILED(hr)) {
        if (error) {
            *error = "ssrcam_vcam.dll registration failed (hr=0x" +
                     std::to_string(static_cast<unsigned long>(hr)) + ")";
        }
        return false;
    }
    return true;
}

class WinVCamSink : public VCamSink {
public:
    ~WinVCamSink() override { Shutdown(); }

    bool EnsureReady(std::string* error, int width_hint, int height_hint, int fps_hint) override {
        std::lock_guard<std::mutex> lk(mu_);
        if (hdr_) return true;

        if (!IsVcamFilterRegistered()) {
            HMODULE dll = nullptr;
            if (!TryRegisterVcamDll(&dll, error)) {
                if (dll) FreeLibrary(dll);
                return false;
            }
            if (dll) FreeLibrary(dll);
        }

        shm_handle_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                         static_cast<DWORD>(vcam::kTotalSharedMemBytes),
                                         vcam::kSharedMemName);
        if (!shm_handle_) {
            if (error) *error = "CreateFileMappingW(SSRCamVideo) failed";
            return false;
        }
        void* view = MapViewOfFile(shm_handle_, FILE_MAP_ALL_ACCESS, 0, 0,
                                   vcam::kTotalSharedMemBytes);
        if (!view) {
            CloseHandle(shm_handle_);
            shm_handle_ = nullptr;
            if (error) *error = "MapViewOfFile(SSRCamVideo) failed";
            return false;
        }

        hdr_ = static_cast<vcam::VCamQueueHeader*>(view);
        std::memset(hdr_, 0, sizeof(vcam::VCamQueueHeader));
        for (uint32_t i = 0; i < vcam::kSlotCount; ++i) {
            hdr_->offsets[i] = static_cast<uint32_t>(sizeof(vcam::VCamQueueHeader)) +
                               i * vcam::kAlignedMaxSlotBytes;
        }
        hdr_->type = 0;
        hdr_->cx = width_hint > 0 ? static_cast<uint32_t>(width_hint) : 1280u;
        hdr_->cy = height_hint > 0 ? static_cast<uint32_t>(height_hint) : 720u;
        int fps = fps_hint > 0 ? fps_hint : 30;
        hdr_->interval = static_cast<uint64_t>(10000000ULL / static_cast<uint64_t>(fps));
        hdr_->state = vcam::kQueueStateStarting;
        return true;
    }

    bool PushFrame(const VideoFrameView& frame) override {
        std::lock_guard<std::mutex> lk(mu_);
        if (!hdr_) return false;
        if (frame.width <= 0 || frame.height <= 0 ||
            frame.width > static_cast<int>(vcam::kMaxSupportedWidth) ||
            frame.height > static_cast<int>(vcam::kMaxSupportedHeight)) {
            return false;
        }

        hdr_->cx = static_cast<uint32_t>(frame.width);
        hdr_->cy = static_cast<uint32_t>(frame.height);

        uint32_t next_idx = hdr_->write_idx + 1;
        uint32_t slot = (next_idx - 1) % vcam::kSlotCount;
        auto* base = reinterpret_cast<uint8_t*>(hdr_);
        auto* fhdr = reinterpret_cast<vcam::VCamFrameHeader*>(base + hdr_->offsets[slot]);
        fhdr->timestamp = static_cast<uint64_t>(std::max<int64_t>(0, frame.pts_us) * 10);
        fhdr->width = static_cast<uint32_t>(frame.width);
        fhdr->height = static_cast<uint32_t>(frame.height);

        uint8_t* dst = reinterpret_cast<uint8_t*>(fhdr) + vcam::kFrameHeaderBytes;
        for (int row = 0; row < frame.height; ++row) {
            std::memcpy(dst + static_cast<size_t>(row) * frame.width,
                        frame.y_plane + static_cast<size_t>(row) * frame.y_linesize,
                        static_cast<size_t>(frame.width));
        }
        uint8_t* uv_dst = dst + static_cast<size_t>(frame.width) * frame.height;
        for (int row = 0; row < frame.height / 2; ++row) {
            std::memcpy(uv_dst + static_cast<size_t>(row) * frame.width,
                        frame.uv_plane + static_cast<size_t>(row) * frame.uv_linesize,
                        static_cast<size_t>(frame.width));
        }

        MemoryBarrier();
        hdr_->write_idx = next_idx;
        hdr_->state = vcam::kQueueStateReady;
        return true;
    }

    void Shutdown() override {
        std::lock_guard<std::mutex> lk(mu_);
        if (hdr_) {
            hdr_->state = vcam::kQueueStateStopping;
            UnmapViewOfFile(hdr_);
            hdr_ = nullptr;
        }
        if (shm_handle_) {
            CloseHandle(shm_handle_);
            shm_handle_ = nullptr;
        }
    }

private:
    std::mutex mu_;
    HANDLE shm_handle_ = nullptr;
    vcam::VCamQueueHeader* hdr_ = nullptr;
};

} // namespace

std::unique_ptr<VCamSink> VCamSink::Create() { return std::make_unique<WinVCamSink>(); }

} // namespace ssrcam
