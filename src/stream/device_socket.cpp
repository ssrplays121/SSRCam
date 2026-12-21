#include "device_socket.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace ssrcam {

std::unique_ptr<DeviceSocket> DeviceSocket::Open(adb::AdbTransport& transport) {
    auto stream = transport.OpenStream("localabstract:scrcpy");
    if (!stream) return nullptr;
    return FromStream(std::move(stream));
}

std::unique_ptr<DeviceSocket> DeviceSocket::FromStream(std::shared_ptr<adb::AdbStream> stream) {
    if (!stream) return nullptr;
    auto sock = std::make_unique<DeviceSocket>();
    sock->stream_ = std::move(stream);
    return sock;
}

bool DeviceSocket::ReadExact(uint8_t* buf, size_t len, int timeout_ms, bool* out_eof) {
    if (out_eof) *out_eof = false;
    if (len == 0) return true;

    if (pending_off_ > 0) {
        pending_.erase(pending_.begin(),
                       pending_.begin() + static_cast<std::ptrdiff_t>(pending_off_));
        pending_off_ = 0;
    }

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    bool first_attempt = true;
    while (pending_.size() < len) {
        int remaining_ms = timeout_ms;
        if (timeout_ms >= 0) {
            auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            remaining_ms = static_cast<int>(rem.count());
            if (remaining_ms <= 0) {
                if (first_attempt) {
                    remaining_ms = 0; // still drain any bytes already buffered
                } else {
                    if (out_eof) *out_eof = !stream_->IsOpen();
                    return false;
                }
            }
        }
        first_attempt = false;
        uint8_t tmp[64 * 1024];
        bool eof = false;
        size_t n = stream_->Read(tmp, sizeof(tmp), remaining_ms, &eof);
        if (n == 0) {
            if (out_eof) *out_eof = eof;
            return false;
        }
        pending_.insert(pending_.end(), tmp, tmp + n);
    }

    std::memcpy(buf, pending_.data(), len);
    pending_off_ = len;
    if (pending_off_ == pending_.size()) {
        pending_.clear();
        pending_off_ = 0;
    }
    return true;
}

size_t DeviceSocket::ReadSome(uint8_t* buf, size_t maxlen, int timeout_ms, bool* out_eof) {
    if (out_eof) *out_eof = false;
    if (pending_off_ < pending_.size()) {
        size_t take = std::min(maxlen, pending_.size() - pending_off_);
        std::memcpy(buf, pending_.data() + pending_off_, take);
        pending_off_ += take;
        if (pending_off_ == pending_.size()) {
            pending_.clear();
            pending_off_ = 0;
        }
        return take;
    }
    return stream_->Read(buf, maxlen, timeout_ms, out_eof);
}

bool DeviceSocket::IsOpen() const {
    return stream_ && (stream_->IsOpen() || pending_off_ < pending_.size());
}

void DeviceSocket::Close() {
    if (stream_) stream_->Close();
}

} // namespace ssrcam
