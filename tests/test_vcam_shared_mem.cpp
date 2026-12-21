#include <doctest.h>
#include <string>
#include "vcam/win_dshow/vcam_shared_mem.h"

TEST_CASE("VCam shared memory layout invariants") {
    using namespace ssrcam::vcam;
    CHECK(sizeof(VCamQueueHeader) == 0x30);
    CHECK(sizeof(VCamFrameHeader) == kFrameHeaderBytes);
    CHECK(kSlotCount == 3);
    CHECK(kTotalSharedMemBytes > sizeof(VCamQueueHeader));
    CHECK(std::wstring(kVcamFriendlyName) == L"SSRCam Camera");
}

TEST_CASE("VCam dimension, stride, bps clamp, and slot bounds helpers") {
    using namespace ssrcam::vcam;

    CHECK(AreValidEvenDimensions(1280, 720));
    CHECK(AreValidEvenDimensions(1920, 1080));
    CHECK(AreValidEvenDimensions(3840, 2160));
    CHECK_FALSE(AreValidEvenDimensions(1281, 720));
    CHECK_FALSE(AreValidEvenDimensions(1280, 721));
    CHECK_FALSE(AreValidEvenDimensions(0, 720));
    CHECK_FALSE(AreValidEvenDimensions(-1280, 720));
    CHECK_FALSE(AreValidEvenDimensions(4096, 2160));

    CHECK(Rgb24Stride(1280) == 3840u);
    CHECK(Rgb24Stride(100) == 300u);
    CHECK(Rgb24Stride(102) == 308u); // 306 rounded up to 4-byte boundary

    // 1080p and 4K at 24bpp 60fps overflow signed 32-bit int without clamping.
    CHECK(ClampBitsPerSecond(1920ULL * 1080ULL * 24ULL * 60ULL) == INT32_MAX);
    CHECK(ClampBitsPerSecond(3840ULL * 2160ULL * 24ULL * 60ULL) == INT32_MAX);
    CHECK(ClampBitsPerSecond(1280ULL * 720ULL * 12ULL * 10ULL) == 110592000L);

    const uint32_t slot0 = static_cast<uint32_t>(sizeof(VCamQueueHeader));
    const uint32_t slot2 = slot0 + 2u * kAlignedMaxSlotBytes;
    CHECK(ValidateSlotOffset(slot0, 1920, 1080));
    CHECK(ValidateSlotOffset(slot2, 3840, 2160));
    CHECK_FALSE(ValidateSlotOffset(0, 1920, 1080));
    CHECK_FALSE(ValidateSlotOffset(slot2 + 64u, 3840, 2160));
    CHECK_FALSE(ValidateSlotOffset(static_cast<uint32_t>(kTotalSharedMemBytes - 8u), 1920, 1080));
    CHECK_FALSE(ValidateSlotOffset(slot0, 1921, 1080));
}
