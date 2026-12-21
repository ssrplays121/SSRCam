// Windows virtual camera output via SSRCam's standalone DirectShow Capture
// Source Filter (ssrcam_vcam.dll -> "SSRCam Camera").
#include "vcam_sink.h"
#include "win_dshow/vcam_shared_mem.h"

#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>

namespace ssrcam {
namespace {

std::wstring GetExeRelativePath(const wchar_t* filename) {
    std::wstring exe_path(MAX_PATH, L'\0');
    while (true) {
        DWORD n = GetModuleFileNameW(nullptr, exe_path.data(), static_cast<DWORD>(exe_path.size()));
        if (n == 0) return filename;
        if (n < exe_path.size()) {
            exe_path.resize(n);
            break;
        }
        if (exe_path.size() >= 32768) return filename;
        exe_path.resize(exe_path.size() * 2);
    }
    size_t slash = exe_path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return filename;
    return exe_path.substr(0, slash + 1) + filename;
}

std::string FormatHResultHex(HRESULT hr) {
    char buf[16] = {};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

bool IsVcamFilterRegistered(const std::wstring& expected_dll_path) {
    std::wstring reg_path = std::wstring(L"CLSID\\") + vcam::kClsidString + L"\\InprocServer32";
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CLASSES_ROOT, reg_path.c_str(), 0, KEY_READ, &key);
    if (rc != ERROR_SUCCESS) return false;
    wchar_t path[MAX_PATH * 4] = {};
    DWORD sz = sizeof(path);
    DWORD type = 0;
    rc = RegQueryValueExW(key, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(path), &sz);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || path[0] == L'\0') return false;
    DWORD attrs = GetFileAttributesW(path);
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;
    if (!expected_dll_path.empty() && _wcsicmp(path, expected_dll_path.c_str()) != 0) {
        return false;
    }

    std::wstring instance_path =
        std::wstring(L"CLSID\\{860BB310-5D01-11D0-BD3B-00A0C911CE86}\\Instance\\") +
        vcam::kClsidString;
    HKEY inst_key = nullptr;
    rc = RegOpenKeyExW(HKEY_CLASSES_ROOT, instance_path.c_str(), 0, KEY_READ, &inst_key);
    if (rc != ERROR_SUCCESS) return false;
    RegCloseKey(inst_key);
    return true;
}

bool TryRegisterVcamDll(const std::wstring& dll_path, HMODULE* out_dll, std::string* error) {
    HMODULE dll = LoadLibraryExW(dll_path.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                     LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
        dll = LoadLibraryW(dll_path.c_str());
    }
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
            *error = "ssrcam_vcam.dll registration failed (hr=" + FormatHResultHex(hr) + ")";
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

        const std::wstring dll_path = GetExeRelativePath(vcam::kVcamDllName);
        if (!IsVcamFilterRegistered(dll_path)) {
            HMODULE dll = nullptr;
            if (!TryRegisterVcamDll(dll_path, &dll, error)) {
                if (dll) FreeLibrary(dll);
                return false;
            }
            if (dll) FreeLibrary(dll);
        }

        SetLastError(ERROR_SUCCESS);
        shm_handle_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                         static_cast<DWORD>(vcam::kTotalSharedMemBytes),
                                         vcam::kSharedMemName);
        if (!shm_handle_) {
            if (error) *error = "CreateFileMappingW(SSRCamVideo) failed";
            return false;
        }
        const bool already_exists = (GetLastError() == ERROR_ALREADY_EXISTS);
        void* view = MapViewOfFile(shm_handle_, FILE_MAP_ALL_ACCESS, 0, 0,
                                   vcam::kTotalSharedMemBytes);
        if (!view) {
            CloseHandle(shm_handle_);
            shm_handle_ = nullptr;
            if (error) *error = "MapViewOfFile(SSRCamVideo) failed";
            return false;
        }

        auto* candidate = static_cast<vcam::VCamQueueHeader*>(view);
        if (already_exists && (candidate->state == vcam::kQueueStateReady ||
                               candidate->state == vcam::kQueueStateStarting)) {
            UnmapViewOfFile(view);
            CloseHandle(shm_handle_);
            shm_handle_ = nullptr;
            if (error) *error = "another SSRCam instance is already using SSRCam Camera";
            return false;
        }

        hdr_ = candidate;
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
        MemoryBarrier();
        hdr_->state = vcam::kQueueStateStarting;
        return true;
    }

    bool PushFrame(const VideoFrameView& frame) override {
        std::lock_guard<std::mutex> lk(mu_);
        if (!hdr_ || !frame.y_plane || !frame.uv_plane) return false;
        if (!vcam::AreValidEvenDimensions(frame.width, frame.height)) return false;
        if (frame.y_linesize < frame.width || frame.uv_linesize < frame.width) return false;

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
        hdr_->cx = static_cast<uint32_t>(frame.width);
        hdr_->cy = static_cast<uint32_t>(frame.height);
        hdr_->write_idx = next_idx;
        hdr_->state = vcam::kQueueStateReady;
        return true;
    }

    void Shutdown() override {
        std::lock_guard<std::mutex> lk(mu_);
        if (hdr_) {
            hdr_->state = vcam::kQueueStateStopping;
            MemoryBarrier();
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
