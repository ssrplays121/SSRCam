#pragma once
#include <cstdint>
#include <optional>
#include <vector>

#include "device_socket.h"

namespace scrcpycam {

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

// Reads one 12-byte scrcpy frame header + payload (or 12-byte session meta
// header when PACKET_FLAG_SESSION is set).
inline PacketReadStatus ReadScrcpyPacket(DeviceSocket& sock, ScrcpyPacket* out,
                                         int timeout_ms = 500) {
    uint8_t hdr[12];
    bool eof = false;
    if (!sock.ReadExact(hdr, sizeof(hdr), timeout_ms, &eof)) {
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

    out->is_session_meta = false;
    out->is_config = (pts_flags & kScrcpyPacketFlagConfig) != 0;
    out->is_key_frame = (pts_flags & kScrcpyPacketFlagKeyFrame) != 0;
    out->pts_us = out->is_config ? 0 : (pts_flags & kScrcpyPtsMask);
    out->width = 0;
    out->height = 0;
    out->payload.resize(size);

    if (!sock.ReadExact(out->payload.data(), size, 5000, &eof)) {
        return eof ? PacketReadStatus::kClosed : PacketReadStatus::kTimeout;
    }
    return PacketReadStatus::kOk;
}

} // namespace scrcpycam
