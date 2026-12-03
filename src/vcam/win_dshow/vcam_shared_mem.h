#pragma once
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

} // namespace ssrcam::vcam
