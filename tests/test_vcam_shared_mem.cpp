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
