#pragma once
#include <cstdint>
#include <cstring>

// ADB host<->device wire protocol. Values below are the documented AOSP
// protocol IDs (interoperability constants — same category of info as an
// HTTP verb table), reimplemented independently here so we don't need to
// shell out to adb.exe/adb.

namespace adb {

constexpr uint32_t MkId(char a, char b, char c, char d) {
    return static_cast<uint32_t>(a) |
           (static_cast<uint32_t>(b) << 8) |
           (static_cast<uint32_t>(c) << 16) |
           (static_cast<uint32_t>(d) << 24);
}

constexpr uint32_t A_SYNC = MkId('S', 'Y', 'N', 'C');
constexpr uint32_t A_CNXN = MkId('C', 'N', 'X', 'N');
constexpr uint32_t A_OPEN = MkId('O', 'P', 'E', 'N');
constexpr uint32_t A_OKAY = MkId('O', 'K', 'A', 'Y');
constexpr uint32_t A_CLSE = MkId('C', 'L', 'S', 'E');
constexpr uint32_t A_WRTE = MkId('W', 'R', 'T', 'E');
constexpr uint32_t A_AUTH = MkId('A', 'U', 'T', 'H');

constexpr uint32_t A_VERSION      = 0x01000001;
constexpr uint32_t A_VERSION_MIN  = 0x01000000;
constexpr uint32_t MAX_PAYLOAD    = 1024 * 1024; // negotiated down if device asks for less

constexpr uint32_t ADB_AUTH_TOKEN       = 1;
constexpr uint32_t ADB_AUTH_SIGNATURE   = 2;
constexpr uint32_t ADB_AUTH_RSAPUBLICKEY = 3;

// USB interface descriptor triple ADB devices advertise (adb interface).
constexpr uint8_t ADB_CLASS    = 0xFF;
constexpr uint8_t ADB_SUBCLASS = 0x42;
constexpr uint8_t ADB_PROTOCOL = 0x01;

#pragma pack(push, 1)
struct Message {
    uint32_t command;
    uint32_t arg0;
    uint32_t arg1;
    uint32_t data_length;
    uint32_t data_crc32;
    uint32_t magic; // command ^ 0xFFFFFFFF
};
#pragma pack(pop)
static_assert(sizeof(Message) == 24, "adb message header must be 24 bytes on the wire");

inline uint32_t Checksum(const uint8_t* data, uint32_t len) {
    // adb historically used a naive additive checksum (not CRC32 despite the
    // field name) for pre-libcrypto handshakes; modern adbd ignores it, but
    // we compute it for compatibility with older devices.
    uint32_t sum = 0;
    for (uint32_t i = 0; i < len; ++i) sum += data[i];
    return sum;
}

inline Message MakeHeader(uint32_t cmd, uint32_t arg0, uint32_t arg1,
                           const uint8_t* data, uint32_t len) {
    Message m{};
    m.command = cmd;
    m.arg0 = arg0;
    m.arg1 = arg1;
    m.data_length = len;
    m.data_crc32 = data ? Checksum(data, len) : 0;
    m.magic = cmd ^ 0xFFFFFFFFu;
    return m;
}

} // namespace adb

