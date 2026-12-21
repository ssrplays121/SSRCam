#include "video_decoder.h"

#include <climits>
#include <cstring>

namespace ssrcam {

namespace {
#if defined(SSRCAM_USE_D3D11VA)
constexpr AVHWDeviceType kHwType = AV_HWDEVICE_TYPE_D3D11VA;
#elif defined(SSRCAM_USE_VAAPI)
constexpr AVHWDeviceType kHwType = AV_HWDEVICE_TYPE_VAAPI;
#else
constexpr AVHWDeviceType kHwType = AV_HWDEVICE_TYPE_NONE;
#endif
} // namespace

VideoDecoder::~VideoDecoder() { Shutdown(); }

bool VideoDecoder::Init(bool hw_accel_preferred, std::string* error) {
    if (InitInternal(hw_accel_preferred, error)) {
        return true;
    }
    if (hw_accel_preferred && kHwType != AV_HWDEVICE_TYPE_NONE) {
        return InitInternal(false, error);
    }
    return false;
}

bool VideoDecoder::InitInternal(bool hw_accel_preferred, std::string* error) {
    Shutdown();

    codec_ = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!codec_) {
        if (error) *error = "H.264 decoder not available in this ffmpeg build";
        return false;
    }
    codec_ctx_ = avcodec_alloc_context3(codec_);
    if (!codec_ctx_) {
        if (error) *error = "avcodec_alloc_context3 failed";
        Shutdown();
        return false;
    }

    codec_ctx_->flags |= AV_CODEC_FLAG_LOW_DELAY;
    codec_ctx_->flags2 |= AV_CODEC_FLAG2_FAST;
    codec_ctx_->thread_count = 1;
    codec_ctx_->has_b_frames = 0;
    codec_ctx_->opaque = this;

    if (hw_accel_preferred && kHwType != AV_HWDEVICE_TYPE_NONE) {
        if (av_hwdevice_ctx_create(&hw_device_ctx_, kHwType, nullptr, nullptr, 0) == 0) {
            for (int i = 0;; ++i) {
                const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec_, i);
                if (!cfg) break;
                if (cfg->device_type == kHwType &&
                    (cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) {
                    hw_pix_fmt_ = cfg->pix_fmt;
                    break;
                }
            }
            if (hw_pix_fmt_ != AV_PIX_FMT_NONE) {
                codec_ctx_->hw_device_ctx = av_buffer_ref(hw_device_ctx_);
                codec_ctx_->get_format = [](AVCodecContext* ctx,
                                            const AVPixelFormat* fmts) -> AVPixelFormat {
                    auto* self = static_cast<VideoDecoder*>(ctx->opaque);
                    if (self && self->hw_pix_fmt_ != AV_PIX_FMT_NONE) {
                        for (const AVPixelFormat* p = fmts; *p != AV_PIX_FMT_NONE; ++p) {
                            if (*p == self->hw_pix_fmt_) return *p;
                        }
                    }
                    return fmts[0];
                };
                using_hw_accel_ = true;
            } else {
                av_buffer_unref(&hw_device_ctx_);
            }
        } else {
            hw_device_ctx_ = nullptr;
        }
    }

    if (avcodec_open2(codec_ctx_, codec_, nullptr) < 0) {
        if (error) *error = "avcodec_open2 failed";
        Shutdown();
        return false;
    }

    frame_ = av_frame_alloc();
    sw_frame_ = av_frame_alloc();
    pkt_ = av_packet_alloc();
    if (!frame_ || !sw_frame_ || !pkt_) {
        if (error) *error = "failed to allocate FFmpeg frame/packet";
        Shutdown();
        return false;
    }
    return true;
}

bool VideoDecoder::FallbackToSoftware(std::string* error) {
    return InitInternal(false, error);
}

bool VideoDecoder::FeedData(const uint8_t* data, size_t len, VCamSink& sink, int* out_frames,
                            std::string* error) {
    if (out_frames) *out_frames = 0;
    if (!codec_ctx_ || !codec_) {
        if (error) *error = "video decoder not initialized";
        return false;
    }
    if (!parser_) {
        parser_ = av_parser_init(codec_->id);
        if (!parser_) {
            if (error) *error = "failed to init H.264 bitstream parser";
            return false;
        }
    }

    const uint8_t* p = data;
    size_t remaining = len;
    while (remaining > 0) {
        const size_t chunk = remaining > static_cast<size_t>(INT_MAX)
                                 ? static_cast<size_t>(INT_MAX)
                                 : remaining;
        uint8_t* out_data = nullptr;
        int out_len = 0;
        int consumed = av_parser_parse2(parser_, codec_ctx_, &out_data, &out_len, p,
                                        static_cast<int>(chunk), AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        if (consumed < 0) {
            if (error) *error = "H.264 parser error";
            return false;
        }
        p += consumed;
        remaining -= static_cast<size_t>(consumed);

        if (out_len > 0) {
            if (!FeedPacket(out_data, static_cast<size_t>(out_len), 0, sink, out_frames, error)) {
                return false;
            }
        }
    }
    return true;
}

bool VideoDecoder::FeedPacket(const uint8_t* data, size_t len, int64_t pts_us, VCamSink& sink,
                              int* out_frames, std::string* error) {
    if (!codec_ctx_ || !pkt_) {
        if (error) *error = "video decoder not initialized";
        return false;
    }
    if (!data || len == 0) return true;
    if (len > static_cast<size_t>(INT_MAX)) {
        if (error) *error = "video packet exceeds INT_MAX bytes";
        return false;
    }

    av_packet_unref(pkt_);
    if (av_new_packet(pkt_, static_cast<int>(len)) < 0) {
        if (error) *error = "av_new_packet failed";
        return false;
    }
    std::memcpy(pkt_->data, data, len);
    pkt_->pts = pts_us;

    if (DecodeAndEmit(pkt_, sink, out_frames, error)) {
        return true;
    }

    // If HW decode failed before producing any valid frame, fall back to software
    // decode and retry this packet once.
    if (using_hw_accel_ && !decoded_any_frame_) {
        std::string sw_err;
        if (FallbackToSoftware(&sw_err)) {
            av_packet_unref(pkt_);
            if (av_new_packet(pkt_, static_cast<int>(len)) >= 0) {
                std::memcpy(pkt_->data, data, len);
                pkt_->pts = pts_us;
                return DecodeAndEmit(pkt_, sink, out_frames, error);
            }
        }
    }
    return false;
}

bool VideoDecoder::DecodeAndEmit(AVPacket* pkt, VCamSink& sink, int* out_frames,
                                 std::string* error) {
    constexpr int kMaxSendRetries = 8;
    bool sent = false;
    for (int attempt = 0; attempt < kMaxSendRetries && !sent; ++attempt) {
        int rc = avcodec_send_packet(codec_ctx_, pkt);
        if (rc == AVERROR(EAGAIN)) {
            if (!DrainFrames(sink, out_frames, error)) return false;
            continue;
        }
        if (rc < 0) {
            char errbuf[128] = {};
            av_strerror(rc, errbuf, sizeof(errbuf));
            if (error) *error = std::string("avcodec_send_packet failed: ") + errbuf;
            return false;
        }
        sent = true;
    }
    if (!sent) {
        if (error) *error = "avcodec_send_packet remained busy (EAGAIN)";
        return false;
    }
    return DrainFrames(sink, out_frames, error);
}

bool VideoDecoder::DrainFrames(VCamSink& sink, int* out_frames, std::string* error) {
    while (true) {
        int rc = avcodec_receive_frame(codec_ctx_, frame_);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) break;
        if (rc < 0) {
            char errbuf[128] = {};
            av_strerror(rc, errbuf, sizeof(errbuf));
            if (error) *error = std::string("avcodec_receive_frame failed: ") + errbuf;
            return false;
        }

        AVFrame* to_emit = frame_;
        if (hw_device_ctx_ && frame_->format == hw_pix_fmt_) {
            if (av_hwframe_transfer_data(sw_frame_, frame_, 0) < 0) {
                if (error) *error = "hwframe transfer failed";
                av_frame_unref(frame_);
                return false;
            }
            sw_frame_->pts = frame_->pts;
            to_emit = sw_frame_;
            using_hw_accel_ = true;
        } else {
            using_hw_accel_ = false;
        }

        bool ok = EmitFrame(to_emit, sink, error);
        if (ok) decoded_any_frame_ = true;
        av_frame_unref(frame_);
        if (to_emit == sw_frame_) av_frame_unref(sw_frame_);
        if (!ok) return false;
        if (out_frames) ++(*out_frames);
    }
    return true;
}

bool VideoDecoder::EmitFrame(AVFrame* frame, VCamSink& sink, std::string* error) {
    auto src_fmt = static_cast<AVPixelFormat>(frame->format);
    if (src_fmt == AV_PIX_FMT_NV12 && frame->data[0] && frame->data[1]) {
        VideoFrameView view;
        view.y_plane = frame->data[0];
        view.uv_plane = frame->data[1];
        view.y_linesize = frame->linesize[0];
        view.uv_linesize = frame->linesize[1];
        view.width = frame->width;
        view.height = frame->height;
        view.pts_us = frame->pts == AV_NOPTS_VALUE ? 0 : frame->pts;
        sink.PushFrame(view);
        return true;
    }

    if (!sws_ || sws_src_w_ != frame->width || sws_src_h_ != frame->height ||
        sws_src_fmt_ != src_fmt) {
        if (sws_) sws_freeContext(sws_);
        sws_ = sws_getContext(frame->width, frame->height, src_fmt, frame->width, frame->height,
                              AV_PIX_FMT_NV12, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        sws_src_w_ = frame->width;
        sws_src_h_ = frame->height;
        sws_src_fmt_ = src_fmt;
    }
    if (!sws_) {
        if (error) *error = "sws_getContext failed";
        return false;
    }

    if (nv12_w_ != frame->width || nv12_h_ != frame->height) {
        nv12_w_ = frame->width;
        nv12_h_ = frame->height;
        nv12_buf_.resize(static_cast<size_t>(nv12_w_) * nv12_h_ * 3 / 2);
    }
    uint8_t* dst_planes[4] = {nv12_buf_.data(), nv12_buf_.data() + size_t(nv12_w_) * nv12_h_,
                              nullptr, nullptr};
    int dst_strides[4] = {nv12_w_, nv12_w_, 0, 0};
    sws_scale(sws_, frame->data, frame->linesize, 0, frame->height, dst_planes, dst_strides);

    VideoFrameView view;
    view.y_plane = dst_planes[0];
    view.uv_plane = dst_planes[1];
    view.y_linesize = nv12_w_;
    view.uv_linesize = nv12_w_;
    view.width = nv12_w_;
    view.height = nv12_h_;
    view.pts_us = frame->pts == AV_NOPTS_VALUE ? 0 : frame->pts;
    // Sink rejection (e.g. consumer not attached yet) must not abort decoding.
    sink.PushFrame(view);
    return true;
}

void VideoDecoder::Shutdown() {
    if (sws_) { sws_freeContext(sws_); sws_ = nullptr; }
    sws_src_w_ = sws_src_h_ = 0;
    sws_src_fmt_ = AV_PIX_FMT_NONE;
    nv12_w_ = nv12_h_ = 0;
    nv12_buf_.clear();

    if (pkt_) { av_packet_free(&pkt_); }
    if (frame_) { av_frame_free(&frame_); }
    if (sw_frame_) { av_frame_free(&sw_frame_); }
    if (parser_) { av_parser_close(parser_); parser_ = nullptr; }
    if (codec_ctx_) { avcodec_free_context(&codec_ctx_); }
    if (hw_device_ctx_) { av_buffer_unref(&hw_device_ctx_); }
    hw_pix_fmt_ = AV_PIX_FMT_NONE;
    using_hw_accel_ = false;
    decoded_any_frame_ = false;
    codec_ = nullptr;
}

} // namespace ssrcam
