#pragma once
#include <cstdint>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libswscale/swscale.h>
}

#include "vcam/vcam_sink.h"

namespace ssrcam {

class VideoDecoder {
public:
    ~VideoDecoder();

    // hw_accel_preferred: try D3D11VA/VAAPI first, silently fall back to
    // software decode if the platform/GPU doesn't support it or init fails.
    bool Init(bool hw_accel_preferred, std::string* error);

    // Feed a chunk of raw H.264 Annex-B elementary stream (parses NAL units).
    bool FeedData(const uint8_t* data, size_t len, VCamSink& sink, int* out_frames,
                  std::string* error);

    // Feed one complete framed H.264 access unit (send_frame_meta=true) directly
    // to the decoder without parser buffering latency.
    bool FeedPacket(const uint8_t* data, size_t len, int64_t pts_us, VCamSink& sink,
                    int* out_frames, std::string* error);

    void Shutdown();

    bool using_hw_accel() const { return using_hw_accel_; }

private:
    bool InitInternal(bool hw_accel_preferred, std::string* error);
    bool FallbackToSoftware(std::string* error);
    bool DecodeAndEmit(AVPacket* pkt, VCamSink& sink, int* out_frames, std::string* error);
    bool DrainFrames(VCamSink& sink, int* out_frames, std::string* error);
    bool EmitFrame(AVFrame* frame, VCamSink& sink, std::string* error);

    const AVCodec* codec_ = nullptr;
    AVCodecContext* codec_ctx_ = nullptr;
    AVCodecParserContext* parser_ = nullptr;
    AVBufferRef* hw_device_ctx_ = nullptr;
    AVPixelFormat hw_pix_fmt_ = AV_PIX_FMT_NONE;
    bool using_hw_accel_ = false;
    bool decoded_any_frame_ = false;

    AVFrame* frame_ = nullptr;
    AVFrame* sw_frame_ = nullptr; // hw-transfer landing spot when hw accel is active
    AVPacket* pkt_ = nullptr;

    SwsContext* sws_ = nullptr;
    int sws_src_w_ = 0, sws_src_h_ = 0;
    AVPixelFormat sws_src_fmt_ = AV_PIX_FMT_NONE;
    std::vector<uint8_t> nv12_buf_;
    int nv12_w_ = 0, nv12_h_ = 0;
};

} // namespace ssrcam
