// Linux virtual camera output via v4l2loopback. v4l2loopback itself ships
// with most distros (`modprobe v4l2loopback`) — no bundled binary needed,
// unlike the Windows path.
#include "vcam_sink.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <string>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>

namespace ssrcam {
namespace {

constexpr const char* kDevicePath = "/dev/video2";

class LinuxVCamSink : public VCamSink {
public:
    ~LinuxVCamSink() override { Shutdown(); }

    bool EnsureReady(std::string* error, int /*width_hint*/, int /*height_hint*/,
                     int /*fps_hint*/) override {
        if (fd_ >= 0) return true;

        if (access(kDevicePath, F_OK) != 0) {
            // Requires passwordless sudo or a polkit rule for modprobe, or
            // pre-load the module out-of-band; documented in README.md.
            int rc = std::system("sudo modprobe v4l2loopback devices=1 video_nr=2 "
                                 "card_label='SSRCam' exclusive_caps=1");
            if (rc != 0 || access(kDevicePath, F_OK) != 0) {
                if (error) {
                    *error = "v4l2loopback not loaded and modprobe failed — "
                             "run: sudo modprobe v4l2loopback devices=1 video_nr=2 "
                             "card_label='SSRCam' exclusive_caps=1";
                }
                return false;
            }
        }

        fd_ = open(kDevicePath, O_WRONLY);
        if (fd_ < 0) {
            if (error) *error = std::string("failed to open ") + kDevicePath;
            return false;
        }
        format_set_ = false;
        return true;
    }

    bool PushFrame(const VideoFrameView& frame) override {
        if (fd_ < 0 || !frame.y_plane || !frame.uv_plane) return false;
        if (frame.width <= 0 || frame.height <= 0 || (frame.width % 2) != 0 ||
            (frame.height % 2) != 0) {
            return false;
        }
        if (frame.y_linesize < frame.width || frame.uv_linesize < frame.width) return false;

        if (!format_set_ || frame.width != cur_w_ || frame.height != cur_h_) {
            v4l2_format fmt{};
            fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
            fmt.fmt.pix.width = static_cast<uint32_t>(frame.width);
            fmt.fmt.pix.height = static_cast<uint32_t>(frame.height);
            fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_NV12;
            fmt.fmt.pix.field = V4L2_FIELD_NONE;
            fmt.fmt.pix.bytesperline = static_cast<uint32_t>(frame.width);
            fmt.fmt.pix.sizeimage = static_cast<uint32_t>(frame.width) *
                                    static_cast<uint32_t>(frame.height) * 3u / 2u;
            if (ioctl(fd_, VIDIOC_S_FMT, &fmt) < 0) return false;
            format_set_ = true;
            cur_w_ = frame.width;
            cur_h_ = frame.height;
            scratch_.resize(static_cast<size_t>(frame.width) * frame.height * 3 / 2);
        }

        // v4l2loopback wants a tightly packed NV12 buffer; repack out of
        // the decoder's (possibly padded) linesize before writing.
        uint8_t* dst = scratch_.data();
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

        return write(fd_, scratch_.data(), scratch_.size()) ==
               static_cast<ssize_t>(scratch_.size());
    }

    void Shutdown() override {
        if (fd_ >= 0) {
            close(fd_);
            fd_ = -1;
        }
    }

private:
    int fd_ = -1;
    bool format_set_ = false;
    int cur_w_ = 0;
    int cur_h_ = 0;
    std::vector<uint8_t> scratch_;
};

} // namespace

std::unique_ptr<VCamSink> VCamSink::Create() { return std::make_unique<LinuxVCamSink>(); }

} // namespace ssrcam
