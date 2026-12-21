#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <libusb-1.0/libusb.h>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

#include "adb_crypto.h"
#include "adb_protocol.h"

namespace adb {

class AdbTransport;

struct UsbDeviceInfo {
    std::string serial;
    std::string display_name; // "USB: <product> (<serial>)"
    std::shared_ptr<libusb_device> device; // ref-counted libusb_device handle
    uint16_t vendor_id = 0;
    uint16_t product_id = 0;
    uint8_t interface_number = 0;
    uint8_t ep_in = 0;
    uint8_t ep_out = 0;
    bool open_failed = false;
};

// One multiplexed ADB stream (maps to a single OPEN/WRTE/OKAY/CLSE local-id
// conversation over the shared USB bulk pipe).
class AdbStream {
public:
    bool Write(const uint8_t* data, size_t len);
    // Blocking read of the next chunk; returns 0 on close or timeout.
    // If out_eof is non-null, sets *out_eof = true when the stream closed
    // (as opposed to a read timeout).
    size_t Read(uint8_t* buf, size_t maxlen, int timeout_ms = -1, bool* out_eof = nullptr);
    void Close();
    bool IsOpen() const { return open_.load(); }
    bool IsEof();

    // Test-only in-memory stream helpers (no USB transport required).
    static std::shared_ptr<AdbStream> CreateForTest() {
        auto s = std::make_shared<AdbStream>();
        s->open_.store(true);
        return s;
    }
    void PushTestBytes(const uint8_t* data, size_t len, bool close_after = false) {
        std::lock_guard<std::mutex> lk(mu_);
        if (data && len > 0) {
            rx_buffer_.insert(rx_buffer_.end(), data, data + len);
        }
        if (close_after) {
            peer_closed_ = true;
            open_.store(false);
        }
        cv_.notify_all();
    }

private:
    friend class AdbTransport;
    struct TransportSlot {
        std::shared_mutex mu;
        AdbTransport* transport = nullptr;
    };
    std::shared_ptr<TransportSlot> transport_slot_;
    uint32_t local_id_ = 0;
    std::atomic<uint32_t> remote_id_{0};
    std::atomic<bool> open_{false};

    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<uint8_t> rx_buffer_;
    bool peer_closed_ = false;
    bool write_ready_ = false;
    bool pending_ack_ = false;
};

// Native replacement for `adb`: talks the ADB USB protocol directly via
// libusb so the app never shells out to adb.exe / adb.
class AdbTransport {
public:
    friend class AdbStream;
    AdbTransport();
    ~AdbTransport();

    static std::vector<UsbDeviceInfo> EnumerateDevices();

    // Claims the interface and runs the CNXN/AUTH handshake. Blocks until
    // the device accepts our RSA key (may require the user to tap "Allow"
    // on the device the first time — same one-time consent `adb` needs;
    // this is Android's own security prompt and is not bypassed here).
    bool Connect(const UsbDeviceInfo& info, std::string* error = nullptr);
    void Disconnect();
    bool IsConnected() const { return connected_.load(); }

    // Opens a new multiplexed stream to `destination` (an adb service
    // string, e.g. "localabstract:scrcpy", "shell:<cmd>", "sync:").
    std::shared_ptr<AdbStream> OpenStream(const std::string& destination);

    // Convenience wrapper for the sync `SEND` sub-protocol (adb push).
    bool PushFile(const std::string& remote_path, const std::vector<uint8_t>& data,
                  int mode = 0644, std::string* error = nullptr);

    // Fires a shell command and returns once it started; does not block on
    // output (scrcpy-server keeps running detached — cleanup=false).
    bool ShellExecFireAndForget(const std::string& command);

private:
    bool SendRaw(uint32_t cmd, uint32_t arg0, uint32_t arg1,
                 const uint8_t* data, uint32_t len);
    void ReaderThreadLoop();
    void HandleIncoming(const Message& hdr, std::vector<uint8_t>& payload);
    void FailHandshakeAndCloseStreams();
    void CloseAllStreams();
    uint32_t NextLocalId() { return next_local_id_.fetch_add(1); }

    std::shared_ptr<AdbStream::TransportSlot> lifetime_slot_;
    libusb_device_handle* handle_ = nullptr;
    int claimed_interface_ = -1;
    uint8_t ep_in_ = 0, ep_out_ = 0;
    std::atomic<uint32_t> max_payload_{MAX_PAYLOAD};

    AdbCrypto crypto_;
    std::atomic<bool> connected_{false};
    std::atomic<bool> auth_signature_sent_{false};

    std::mutex send_mu_;
    std::thread reader_thread_;
    std::atomic<bool> reader_running_{false};

    std::mutex streams_mu_;
    std::map<uint32_t, std::shared_ptr<AdbStream>> streams_by_local_id_;
    std::atomic<uint32_t> next_local_id_{1};

    // Used to block the calling thread on the CNXN/AUTH handshake.
    std::mutex handshake_mu_;
    std::condition_variable handshake_cv_;
    bool handshake_done_ = false;
    bool handshake_ok_ = false;
};

} // namespace adb
