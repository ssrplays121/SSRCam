#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace scrcpycam {

// One decoded NV12 frame, ready to hand to the OS virtual-camera driver.
// linesize may exceed width due to decoder padding/alignment — sinks must
// respect it rather than assuming linesize == width.
struct VideoFrameView {
    const uint8_t* y_plane;
    const uint8_t* uv_plane; // interleaved U/V (NV12)
    int y_linesize;
    int uv_linesize;
    int width;
    int height;
    int64_t pts_us;
};

class VCamSink {
public:
    virtual ~VCamSink() = default;

    // Registers/creates the virtual camera device if needed (OBS Virtual Camera
    // shared-memory queue on Windows, v4l2loopback module load on Linux).
    // Safe to call repeatedly; no-ops once already set up.
    virtual bool EnsureReady(std::string* error, int width_hint = 0, int height_hint = 0,
                             int fps_hint = 0) = 0;

    virtual bool PushFrame(const VideoFrameView& frame) = 0;

    virtual void Shutdown() = 0;

    // Factory — picks the platform implementation.
    static std::unique_ptr<VCamSink> Create();
};

} // namespace scrcpycam
