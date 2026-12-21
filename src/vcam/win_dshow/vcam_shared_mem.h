#pragma once
#include <climits>
#include <cstddef>
#include <cstdint>

namespace ssrcam::vcam {

// Dedicated SSRCam shared-memory section (independent of OBS Virtual Camera).
inline constexpr wchar_t kSharedMemName[] = L"Local\\SSRCamVideo";
inline constexpr wchar_t kVcamDllName[] = L"ssrcam_vcam.dll";
inline constexpr wchar_t kVcamFriendlyName[] = L"SSRCam Camera";

// Unique CLSID for SSRCam Camera DirectShow Source Filter:
// {8D4F6A21-3B9C-4E12-9A45-7C1D8E2F3A01}
inline constexpr wchar_t kClsidString[] = L"{8D4F6A21-3B9C-4E12-9A45-7C1D8E2F3A01}";

inline constexpr uint32_t kQueueStateInvalid = 0;
inline constexpr uint32_t kQueueStateStarting = 1;
inline constexpr uint32_t kQueueStateReady = 2;
inline constexpr uint32_t kQueueStateStopping = 3;

inline constexpr uint32_t kSlotCount = 3;
inline constexpr uint32_t kFrameHeaderBytes = 32;
inline constexpr uint32_t kMaxSupportedWidth = 3840;
inline constexpr uint32_t kMaxSupportedHeight = 2160;
inline constexpr uint32_t kMaxSlotPayloadBytes = kMaxSupportedWidth * kMaxSupportedHeight * 3 / 2;
inline constexpr uint32_t kAlignedMaxSlotBytes = (kFrameHeaderBytes + kMaxSlotPayloadBytes + 31u) & ~31u;

#pragma pack(push, 8)
struct VCamQueueHeader {
    volatile uint32_t write_idx;
    volatile uint32_t read_idx;
    volatile uint32_t state;
    uint32_t offsets[kSlotCount];
    uint32_t type; // 0 = NV12 video
    uint32_t cx;
    uint32_t cy;
    uint32_t reserved;
    uint64_t interval; // 100ns units (e.g. 333333 for 30fps)
};

struct VCamFrameHeader {
    uint64_t timestamp; // 100ns units
    uint32_t width;
    uint32_t height;
    uint32_t reserved[4];
};
#pragma pack(pop)

static_assert(offsetof(VCamQueueHeader, write_idx) == 0x00, "VCamQueueHeader layout mismatch");
static_assert(offsetof(VCamQueueHeader, read_idx) == 0x04, "VCamQueueHeader layout mismatch");
static_assert(offsetof(VCamQueueHeader, state) == 0x08, "VCamQueueHeader layout mismatch");
static_assert(offsetof(VCamQueueHeader, offsets) == 0x0c, "VCamQueueHeader layout mismatch");
static_assert(offsetof(VCamQueueHeader, cx) == 0x1c, "VCamQueueHeader layout mismatch");
static_assert(offsetof(VCamQueueHeader, cy) == 0x20, "VCamQueueHeader layout mismatch");
static_assert(offsetof(VCamQueueHeader, interval) == 0x28, "VCamQueueHeader layout mismatch");
static_assert(sizeof(VCamQueueHeader) == 0x30, "VCamQueueHeader size mismatch");
static_assert(sizeof(VCamFrameHeader) == kFrameHeaderBytes, "VCamFrameHeader size mismatch");

inline constexpr size_t kTotalSharedMemBytes =
    sizeof(VCamQueueHeader) + static_cast<size_t>(kSlotCount) * kAlignedMaxSlotBytes;

inline bool AreValidEvenDimensions(int width, int height) {
    return width > 0 && height > 0 && (width % 2) == 0 && (height % 2) == 0 &&
           width <= static_cast<int>(kMaxSupportedWidth) &&
           height <= static_cast<int>(kMaxSupportedHeight);
}

inline uint32_t Rgb24Stride(int width) {
    if (width <= 0) return 0;
    return (static_cast<uint32_t>(width) * 3u + 3u) & ~3u;
}

inline long ClampBitsPerSecond(uint64_t bps) {
    constexpr uint64_t kMaxLong = static_cast<uint64_t>(INT32_MAX);
    return static_cast<long>(bps > kMaxLong ? kMaxLong : bps);
}

inline bool ValidateSlotOffset(uint32_t offset, uint32_t width, uint32_t height,
                               size_t total_bytes = kTotalSharedMemBytes) {
    if (offset < sizeof(VCamQueueHeader) || offset >= total_bytes) return false;
    if (!AreValidEvenDimensions(static_cast<int>(width), static_cast<int>(height))) return false;
    const size_t nv12_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 3 / 2;
    if (nv12_bytes > total_bytes - kFrameHeaderBytes) return false;
    const size_t needed = static_cast<size_t>(kFrameHeaderBytes) + nv12_bytes;
    return static_cast<size_t>(offset) <= total_bytes - needed;
}

} // namespace ssrcam::vcam
