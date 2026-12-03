#include <doctest.h>
#include "app/app_state.h"

TEST_CASE("Resolution::Label and StreamSettings defaults") {
    ssrcam::Resolution r{1920, 1080};
    CHECK(r.Label() == "1920x1080");

    ssrcam::StreamSettings s;
    CHECK(s.facing == ssrcam::CameraFacing::kBack);
    CHECK(s.fps == 30);
    CHECK(s.enable_audio);
    CHECK(s.hw_accel);

    ssrcam::StreamMetrics m;
    CHECK(m.state == ssrcam::AppState::kDisconnected);
    CHECK_FALSE(m.usb_connected);
    CHECK_FALSE(m.vcam_ready);
}
