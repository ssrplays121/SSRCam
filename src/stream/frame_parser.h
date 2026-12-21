#pragma once
#include <cstdint>
#include <optional>
#include <vector>

#include "device_socket.h"

namespace ssrcam {

// Wire framing constants verified against embedded scrcpy-server.jar (v4.1):
//   Streamer.PACKET_FLAG_SESSION   = 0x8000000000000000
//   Streamer.PACKET_FLAG_CONFIG    = 0x4000000000000000
//   Streamer.PACKET_FLAG_KEY_FRAME = 0x2000000000000000
constexpr uint64_t kScrcpyPacketFlagSession = 1ULL << 63;
constexpr uint64_t kScrcpyPacketFlagConfig = 1ULL << 62;
constexpr uint64_t kScrcpyPacketFlagKeyFrame = 1ULL << 61;
constexpr uint64_t kScrcpyPtsMask = (1ULL << 61) - 1ULL;

constexpr uint32_t kCodecIdH264 = 0x68323634u; // 'h264'
constexpr uint32_t kCodecIdOpus = 0x6f707573u; // 'opus'

inline uint32_t ReadBe32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline uint64_t ReadBe64(const uint8_t* p) {
    return (uint64_t(ReadBe32(p)) << 32) | uint64_t(ReadBe32(p + 4));
}

struct ScrcpyPacket {
    bool is_session_meta = false;
    bool is_config = false;
    bool is_key_frame = false;
    uint64_t pts_us = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> payload;
};

enum class PacketReadStatus {
    kOk,
    kTimeout,
    kPayloadTimeout,
    kClosed,
    kInvalid,
};

inline PacketReadStatus ReadStreamCodecId(DeviceSocket& sock, uint32_t* out_codec_id,
                                          int timeout_ms = 5000) {
    uint8_t buf[4];
    bool eof = false;
    if (!sock.ReadExact(buf, sizeof(buf), timeout_ms, &eof)) {
        return eof ? PacketReadStatus::kClosed : PacketReadStatus::kTimeout;
    }
    *out_codec_id = ReadBe32(buf);
    return PacketReadStatus::kOk;
}

// Stateful packet reader that preserves partial payload progress across
// timeouts so slow frames (e.g. 4K keyframes) never desync the stream.
class ScrcpyStreamReader {
public:
    void Reset() {
        has_header_ = false;
        payload_offset_ = 0;
        pending_ = ScrcpyPacket{};
    }

    bool HasPartialPacket() const { return has_header_; }

    PacketReadStatus ReadPacket(DeviceSocket& sock, ScrcpyPacket* out, int header_timeout_ms = 500,
                                int payload_timeout_ms = 500) {
        if (!has_header_) {
            uint8_t hdr[12];
            bool eof = false;
            if (!sock.ReadExact(hdr, sizeof(hdr), header_timeout_ms, &eof)) {
                return eof ? PacketReadStatus::kClosed : PacketReadStatus::kTimeout;
            }

            uint64_t pts_flags = ReadBe64(hdr);
            if ((pts_flags & kScrcpyPacketFlagSession) != 0) {
                out->is_session_meta = true;
                out->is_config = false;
                out->is_key_frame = false;
                out->pts_us = 0;
                out->width = ReadBe32(hdr + 4);
                out->height = ReadBe32(hdr + 8);
                out->payload.clear();
                return PacketReadStatus::kOk;
            }

            uint32_t size = ReadBe32(hdr + 8);
            if (size == 0 || size > (16u << 20)) { // sanity bound: 16 MiB
                return PacketReadStatus::kInvalid;
            }

            pending_.is_session_meta = false;
            pending_.is_config = (pts_flags & kScrcpyPacketFlagConfig) != 0;
            pending_.is_key_frame = (pts_flags & kScrcpyPacketFlagKeyFrame) != 0;
            pending_.pts_us = pending_.is_config ? 0 : (pts_flags & kScrcpyPtsMask);
            pending_.width = 0;
            pending_.height = 0;
            pending_.payload.resize(size);
            payload_offset_ = 0;
            has_header_ = true;
        }

        while (payload_offset_ < pending_.payload.size()) {
            bool eof = false;
            size_t n = sock.ReadSome(pending_.payload.data() + payload_offset_,
                                     pending_.payload.size() - payload_offset_,
                                     payload_timeout_ms, &eof);
            if (n == 0) {
                return eof ? PacketReadStatus::kClosed : PacketReadStatus::kPayloadTimeout;
            }
            payload_offset_ += n;
        }

        *out = std::move(pending_);
        pending_ = ScrcpyPacket{};
        payload_offset_ = 0;
        has_header_ = false;
        return PacketReadStatus::kOk;
    }

private:
    bool has_header_ = false;
    size_t payload_offset_ = 0;
    ScrcpyPacket pending_;
};

// Reads one 12-byte scrcpy frame header + payload (or 12-byte session meta
// header when PACKET_FLAG_SESSION is set). Note: if kPayloadTimeout is
// returned, a stateless caller cannot retry without losing sync; prefer
// ScrcpyStreamReader for live streams.
inline PacketReadStatus ReadScrcpyPacket(DeviceSocket& sock, ScrcpyPacket* out,
                                         int timeout_ms = 500, int payload_timeout_ms = 5000) {
    ScrcpyStreamReader reader;
    return reader.ReadPacket(sock, out, timeout_ms, payload_timeout_ms);
}

} // namespace ssrcam
