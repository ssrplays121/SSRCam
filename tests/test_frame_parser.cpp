#include <doctest.h>
#include <vector>
#include "stream/frame_parser.h"

namespace {
void AppendBe32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(x & 0xFF));
}
void AppendBe64(std::vector<uint8_t>& v, uint64_t x) {
    AppendBe32(v, static_cast<uint32_t>(x >> 32));
    AppendBe32(v, static_cast<uint32_t>(x & 0xFFFFFFFFu));
}
} // namespace

TEST_CASE("ReadBe32 and ReadBe64 helpers") {
    const uint8_t b32[4] = {0x68, 0x32, 0x36, 0x34};
    CHECK(ssrcam::ReadBe32(b32) == ssrcam::kCodecIdH264);

    const uint8_t b64[8] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    CHECK(ssrcam::ReadBe64(b64) == 0x0102030405060708ULL);
}

TEST_CASE("ReadStreamCodecId and ReadScrcpyPacket via in-memory DeviceSocket") {
    auto stream = adb::AdbStream::CreateForTest();
    std::vector<uint8_t> bytes;
    AppendBe32(bytes, ssrcam::kCodecIdH264);

    // Session meta packet: flag + width=1920 + height=1080
    AppendBe64(bytes, ssrcam::kScrcpyPacketFlagSession);
    // Overwrite lower 32 bits of the 64-bit header + next 4 bytes as width/height
    bytes.resize(bytes.size() - 4);
    AppendBe32(bytes, 1920);
    AppendBe32(bytes, 1080);

    // Keyframe packet: flag | pts=12345, size=3, payload={0xAA, 0xBB, 0xCC}
    AppendBe64(bytes, ssrcam::kScrcpyPacketFlagKeyFrame | 12345ULL);
    AppendBe32(bytes, 3);
    bytes.push_back(0xAA);
    bytes.push_back(0xBB);
    bytes.push_back(0xCC);

    stream->PushTestBytes(bytes.data(), bytes.size(), true);
    auto sock = ssrcam::DeviceSocket::FromStream(stream);
    REQUIRE(sock != nullptr);

    uint32_t codec_id = 0;
    CHECK(ssrcam::ReadStreamCodecId(*sock, &codec_id, 100) == ssrcam::PacketReadStatus::kOk);
    CHECK(codec_id == ssrcam::kCodecIdH264);

    ssrcam::ScrcpyPacket pkt;
    CHECK(ssrcam::ReadScrcpyPacket(*sock, &pkt, 100) == ssrcam::PacketReadStatus::kOk);
    CHECK(pkt.is_session_meta);
    CHECK(pkt.width == 1920u);
    CHECK(pkt.height == 1080u);

    CHECK(ssrcam::ReadScrcpyPacket(*sock, &pkt, 100) == ssrcam::PacketReadStatus::kOk);
    CHECK_FALSE(pkt.is_session_meta);
    CHECK(pkt.is_key_frame);
    CHECK(pkt.pts_us == 12345ULL);
    CHECK(pkt.payload == std::vector<uint8_t>{0xAA, 0xBB, 0xCC});

    CHECK(ssrcam::ReadScrcpyPacket(*sock, &pkt, 100) == ssrcam::PacketReadStatus::kClosed);
}

TEST_CASE("ReadScrcpyPacket rejects zero-size packets as invalid") {
    auto stream = adb::AdbStream::CreateForTest();
    std::vector<uint8_t> bytes;
    AppendBe64(bytes, 500ULL);
    AppendBe32(bytes, 0);
    stream->PushTestBytes(bytes.data(), bytes.size(), true);

    auto sock = ssrcam::DeviceSocket::FromStream(stream);
    ssrcam::ScrcpyPacket pkt;
    CHECK(ssrcam::ReadScrcpyPacket(*sock, &pkt, 100) == ssrcam::PacketReadStatus::kInvalid);
}

TEST_CASE("ScrcpyStreamReader preserves partial payload across timeout") {
    auto stream = adb::AdbStream::CreateForTest();
    std::vector<uint8_t> part1;
    AppendBe64(part1, ssrcam::kScrcpyPacketFlagKeyFrame | 777ULL);
    AppendBe32(part1, 5);
    part1.push_back(0x11);
    part1.push_back(0x22);
    stream->PushTestBytes(part1.data(), part1.size(), false);

    auto sock = ssrcam::DeviceSocket::FromStream(stream);
    ssrcam::ScrcpyStreamReader reader;
    ssrcam::ScrcpyPacket pkt;

    CHECK(reader.ReadPacket(*sock, &pkt, 50, 20) == ssrcam::PacketReadStatus::kPayloadTimeout);
    CHECK(reader.HasPartialPacket());

    const uint8_t part2[] = {0x33, 0x44, 0x55};
    stream->PushTestBytes(part2, sizeof(part2), true);

    CHECK(reader.ReadPacket(*sock, &pkt, 50, 50) == ssrcam::PacketReadStatus::kOk);
    CHECK_FALSE(reader.HasPartialPacket());
    CHECK(pkt.is_key_frame);
    CHECK(pkt.pts_us == 777ULL);
    CHECK(pkt.payload == std::vector<uint8_t>{0x11, 0x22, 0x33, 0x44, 0x55});
}

TEST_CASE("Stateless ReadScrcpyPacket distinguishes payload timeout") {
    auto stream = adb::AdbStream::CreateForTest();
    std::vector<uint8_t> bytes;
    AppendBe64(bytes, 999ULL);
    AppendBe32(bytes, 10);
    bytes.push_back(0x01);
    stream->PushTestBytes(bytes.data(), bytes.size(), false);

    auto sock = ssrcam::DeviceSocket::FromStream(stream);
    ssrcam::ScrcpyPacket pkt;
    CHECK(ssrcam::ReadScrcpyPacket(*sock, &pkt, 50, 20) ==
          ssrcam::PacketReadStatus::kPayloadTimeout);
}

TEST_CASE("DeviceSocket ReadExact with timeout 0 consumes buffered bytes") {
    auto stream = adb::AdbStream::CreateForTest();
    const uint8_t data[] = {0xDE, 0xAD, 0xBE, 0xEF};
    stream->PushTestBytes(data, sizeof(data), false);

    auto sock = ssrcam::DeviceSocket::FromStream(stream);
    uint8_t out[4] = {};
    CHECK(sock->ReadExact(out, sizeof(out), 0));
    CHECK(out[0] == 0xDE);
    CHECK(out[3] == 0xEF);
}
