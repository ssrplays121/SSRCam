#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "adb/adb_transport.h"

namespace ssrcam {

// scrcpy-server, run with tunnel_forward=true, LISTENs on the device at
// localabstract:scrcpy and accepts one connection per enabled stream (video
// first, then audio if enabled, then control if enabled — we run with
// control=false). We skip the loopback TCP proxy and open the ADB stream
// directly.
class DeviceSocket {
public:
    static std::unique_ptr<DeviceSocket> Open(adb::AdbTransport& transport);
    static std::unique_ptr<DeviceSocket> FromStream(std::shared_ptr<adb::AdbStream> stream);

    // Fills exactly `len` bytes or returns false on EOF/error/timeout.
    // If out_eof is non-null, sets *out_eof = true when the underlying stream
    // closed cleanly or errored (rather than timing out).
    bool ReadExact(uint8_t* buf, size_t len, int timeout_ms = 5000, bool* out_eof = nullptr);

    // Returns whatever's available right now (1..maxlen bytes), or 0 on
    // EOF/timeout (with *out_eof distinguishing the two).
    size_t ReadSome(uint8_t* buf, size_t maxlen, int timeout_ms = 1000, bool* out_eof = nullptr);

    bool IsOpen() const;
    void Close();
    std::shared_ptr<adb::AdbStream> UnderlyingStream() const { return stream_; }

private:
    std::shared_ptr<adb::AdbStream> stream_;
    std::vector<uint8_t> pending_;
    size_t pending_off_ = 0;
};

} // namespace ssrcam
