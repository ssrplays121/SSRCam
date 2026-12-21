#include "adb_transport.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace adb {

namespace {
constexpr int kUsbTimeoutMs = 5000;
constexpr int kUsbReadPollTimeoutMs = 200;
constexpr int kHandshakeTimeoutSec = 30;
constexpr size_t kMaxStreamRxBufferBytes = 8 * 1024 * 1024;
// adbd expects the CNXN identity payload to include its trailing NUL —
// sizeof() on a string literal already counts that terminator, so callers
// send sizeof(kSystemIdentity) (not -1) bytes for this one.
constexpr char kSystemIdentity[] = "host::features=shell_v2,cmd";

class LibusbContext {
public:
    static libusb_context* Get() {
        static LibusbContext instance;
        return instance.ctx_;
    }

private:
    LibusbContext() {
        if (libusb_init(&ctx_) != 0) {
            ctx_ = nullptr;
        }
    }
    ~LibusbContext() {
        if (ctx_) {
            libusb_exit(ctx_);
            ctx_ = nullptr;
        }
    }
    libusb_context* ctx_ = nullptr;
};

std::shared_ptr<libusb_device> WrapDevice(libusb_device* dev) {
    if (!dev) return nullptr;
    return std::shared_ptr<libusb_device>(libusb_ref_device(dev),
                                          [](libusb_device* d) { libusb_unref_device(d); });
}

// Finds the bulk IN/OUT endpoints on the ADB interface (class/subclass/
// protocol triple below is what adbd advertises on every Android device).
bool FindAdbInterface(libusb_device* dev, uint8_t* out_iface,
                      uint8_t* out_ep_in, uint8_t* out_ep_out) {
    libusb_config_descriptor* cfg = nullptr;
    if (libusb_get_active_config_descriptor(dev, &cfg) != 0) return false;

    bool found = false;
    for (int i = 0; i < cfg->bNumInterfaces && !found; ++i) {
        const libusb_interface& iface = cfg->interface[i];
        for (int a = 0; a < iface.num_altsetting && !found; ++a) {
            const libusb_interface_descriptor& d = iface.altsetting[a];
            if (d.bInterfaceClass != ADB_CLASS ||
                d.bInterfaceSubClass != ADB_SUBCLASS ||
                d.bInterfaceProtocol != ADB_PROTOCOL) {
                continue;
            }
            uint8_t ep_in = 0, ep_out = 0;
            for (int e = 0; e < d.bNumEndpoints; ++e) {
                const libusb_endpoint_descriptor& ep = d.endpoint[e];
                bool is_in = (ep.bEndpointAddress & LIBUSB_ENDPOINT_IN) != 0;
                bool is_bulk = (ep.bmAttributes & 0x3) == LIBUSB_TRANSFER_TYPE_BULK;
                if (!is_bulk) continue;
                if (is_in) ep_in = ep.bEndpointAddress;
                else ep_out = ep.bEndpointAddress;
            }
            if (ep_in && ep_out) {
                *out_iface = d.bInterfaceNumber;
                *out_ep_in = ep_in;
                *out_ep_out = ep_out;
                found = true;
            }
        }
    }
    libusb_free_config_descriptor(cfg);
    return found;
}
} // namespace

AdbTransport::AdbTransport() : lifetime_slot_(std::make_shared<AdbStream::TransportSlot>()) {
    lifetime_slot_->transport = this;
}

AdbTransport::~AdbTransport() {
    Disconnect();
    std::unique_lock<std::shared_mutex> lk(lifetime_slot_->mu);
    lifetime_slot_->transport = nullptr;
}

std::vector<UsbDeviceInfo> AdbTransport::EnumerateDevices() {
    std::vector<UsbDeviceInfo> out;
    libusb_context* ctx = LibusbContext::Get();
    if (!ctx) return out;

    libusb_device** list = nullptr;
    ssize_t count = libusb_get_device_list(ctx, &list);
    if (count < 0 || !list) return out;

    for (ssize_t i = 0; i < count; ++i) {
        libusb_device* dev = list[i];
        uint8_t iface = 0, ep_in = 0, ep_out = 0;
        if (!FindAdbInterface(dev, &iface, &ep_in, &ep_out)) continue;

        libusb_device_descriptor desc{};
        libusb_get_device_descriptor(dev, &desc);

        UsbDeviceInfo info;
        info.vendor_id = desc.idVendor;
        info.product_id = desc.idProduct;
        info.device = WrapDevice(dev);
        info.interface_number = iface;
        info.ep_in = ep_in;
        info.ep_out = ep_out;

        libusb_device_handle* h = nullptr;
        int open_rc = libusb_open(dev, &h);
        if (open_rc == 0 && h) {
            char serial[256] = {0};
            char product[256] = {0};
            if (desc.iSerialNumber) {
                libusb_get_string_descriptor_ascii(
                    h, desc.iSerialNumber, reinterpret_cast<unsigned char*>(serial), sizeof(serial));
            }
            if (desc.iProduct) {
                libusb_get_string_descriptor_ascii(
                    h, desc.iProduct, reinterpret_cast<unsigned char*>(product), sizeof(product));
            }
            libusb_close(h);

            info.serial = serial[0] ? serial : "unknown";
            info.display_name = std::string("USB: ") +
                                (product[0] ? product : "Android device") +
                                " (" + info.serial + ")";
        } else {
            char id_buf[64];
            std::snprintf(id_buf, sizeof(id_buf), "%04x:%04x@%u.%u",
                          desc.idVendor, desc.idProduct,
                          libusb_get_bus_number(dev), libusb_get_device_address(dev));
            info.open_failed = true;
            info.serial = id_buf;
            info.display_name = std::string("USB: Android ADB [") + id_buf +
                                "] (busy/no access - close adb.exe?)";
        }
        out.push_back(std::move(info));
    }
    libusb_free_device_list(list, 1);
    return out;
}

bool AdbTransport::SendRaw(uint32_t cmd, uint32_t arg0, uint32_t arg1,
                           const uint8_t* data, uint32_t len) {
    std::lock_guard<std::mutex> lk(send_mu_);
    if (!handle_) return false;

    auto send_all = [this](const uint8_t* ptr, uint32_t total) -> bool {
        uint32_t sent = 0;
        while (sent < total) {
            int transferred = 0;
            int rc = libusb_bulk_transfer(
                handle_, ep_out_, const_cast<uint8_t*>(ptr + sent),
                static_cast<int>(total - sent), &transferred, kUsbTimeoutMs);
            if (rc != 0 || transferred <= 0) return false;
            sent += static_cast<uint32_t>(transferred);
        }
        return true;
    };

    Message hdr = MakeHeader(cmd, arg0, arg1, data, len);
    if (!send_all(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr))) return false;
    if (len > 0 && data) {
        if (!send_all(data, len)) return false;
    }
    return true;
}

bool AdbTransport::Connect(const UsbDeviceInfo& info, std::string* error) {
    Disconnect();

    if (!LibusbContext::Get()) {
        if (error) *error = "libusb_init failed";
        return false;
    }
    if (!info.device) {
        if (error) *error = "invalid USB device handle";
        return false;
    }
    int open_rc = libusb_open(info.device.get(), &handle_);
    if (open_rc != 0 || !handle_) {
        handle_ = nullptr;
        if (error) {
            *error = std::string("libusb_open failed (") + libusb_error_name(open_rc) +
                     " — close adb.exe / check WinUSB driver or udev permissions)";
        }
        return false;
    }
    libusb_set_auto_detach_kernel_driver(handle_, 1);
    int claim_rc = libusb_claim_interface(handle_, info.interface_number);
    if (claim_rc != 0) {
        libusb_close(handle_);
        handle_ = nullptr;
        if (error) {
            *error = std::string("libusb_claim_interface failed (") +
                     libusb_error_name(claim_rc) + " — close adb.exe / scrcpy?)";
        }
        return false;
    }
    claimed_interface_ = info.interface_number;
    ep_in_ = info.ep_in;
    ep_out_ = info.ep_out;
    max_payload_ = MAX_PAYLOAD;
    auth_signature_sent_ = false;

    if (!crypto_.LoadOrGenerate()) {
        Disconnect();
        if (error) *error = "failed to load/generate ADB RSA key";
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(handshake_mu_);
        handshake_done_ = false;
        handshake_ok_ = false;
    }

    reader_running_ = true;
    reader_thread_ = std::thread(&AdbTransport::ReaderThreadLoop, this);

    // Kick off the handshake: CNXN carries our system identity string.
    if (!SendRaw(A_CNXN, A_VERSION, MAX_PAYLOAD,
                 reinterpret_cast<const uint8_t*>(kSystemIdentity),
                 sizeof(kSystemIdentity))) {
        Disconnect();
        if (error) *error = "failed to send CNXN";
        return false;
    }

    bool ok = false;
    bool done = false;
    {
        std::unique_lock<std::mutex> lk(handshake_mu_);
        done = handshake_cv_.wait_for(lk, std::chrono::seconds(kHandshakeTimeoutSec),
                                      [this] { return handshake_done_; });
        ok = handshake_ok_;
    }
    if (!done || !ok) {
        Disconnect();
        if (error) {
            *error = done ? "device rejected connection or disconnected"
                          : "handshake timed out — unlock phone and accept the "
                            "USB debugging prompt";
        }
        return false;
    }
    connected_ = true;
    return true;
}

void AdbTransport::Disconnect() {
    {
        std::lock_guard<std::mutex> slk(streams_mu_);
        connected_ = false;
    }
    reader_running_ = false;
    {
        std::lock_guard<std::mutex> lk(handshake_mu_);
        if (!handshake_done_) {
            handshake_done_ = true;
            handshake_ok_ = false;
        }
    }
    handshake_cv_.notify_all();

    if (reader_thread_.joinable()) {
        reader_thread_.join();
    }

    {
        std::lock_guard<std::mutex> send_lk(send_mu_);
        if (handle_) {
            if (claimed_interface_ >= 0) {
                libusb_release_interface(handle_, claimed_interface_);
            }
            libusb_close(handle_);
            handle_ = nullptr;
        }
        claimed_interface_ = -1;
    }

    CloseAllStreams();
}

void AdbTransport::FailHandshakeAndCloseStreams() {
    {
        std::lock_guard<std::mutex> slk(streams_mu_);
        connected_ = false;
    }
    {
        std::lock_guard<std::mutex> lk(handshake_mu_);
        if (!handshake_done_) {
            handshake_done_ = true;
            handshake_ok_ = false;
        }
    }
    handshake_cv_.notify_all();
    CloseAllStreams();
}

void AdbTransport::CloseAllStreams() {
    std::map<uint32_t, std::shared_ptr<AdbStream>> streams;
    {
        std::lock_guard<std::mutex> lk(streams_mu_);
        streams.swap(streams_by_local_id_);
    }
    for (auto& [id, s] : streams) {
        s->open_ = false;
        {
            std::lock_guard<std::mutex> slk(s->mu_);
            s->peer_closed_ = true;
            s->pending_ack_ = false;
        }
        s->cv_.notify_all();
    }
}

void AdbTransport::ReaderThreadLoop() {
    while (reader_running_) {
        Message hdr{};
        int transferred = 0;
        int rc = libusb_bulk_transfer(handle_, ep_in_, reinterpret_cast<uint8_t*>(&hdr),
                                      sizeof(hdr), &transferred, kUsbReadPollTimeoutMs);
        if (rc == LIBUSB_ERROR_TIMEOUT) continue;
        if (rc == 0 && transferred == 0) continue; // USB ZLP
        if (rc != 0 || transferred != sizeof(hdr)) {
            FailHandshakeAndCloseStreams();
            break;
        }

        if (hdr.magic != (hdr.command ^ 0xFFFFFFFFu) || hdr.data_length > MAX_PAYLOAD) {
            // Desynced or corrupt ADB frame header — drop transport cleanly.
            FailHandshakeAndCloseStreams();
            break;
        }

        std::vector<uint8_t> payload;
        if (hdr.data_length > 0) {
            payload.resize(hdr.data_length);
            uint32_t got = 0;
            bool payload_ok = true;
            while (got < hdr.data_length && reader_running_) {
                int chunk = 0;
                uint32_t want = std::min<uint32_t>(hdr.data_length - got, max_payload_.load());
                rc = libusb_bulk_transfer(handle_, ep_in_, payload.data() + got,
                                          static_cast<int>(want), &chunk, kUsbReadPollTimeoutMs);
                if (rc == LIBUSB_ERROR_TIMEOUT) continue;
                if (rc != 0) {
                    payload_ok = false;
                    break;
                }
                got += static_cast<uint32_t>(chunk);
            }
            if (!payload_ok || got != hdr.data_length) {
                FailHandshakeAndCloseStreams();
                break;
            }
        }
        HandleIncoming(hdr, payload);
    }
}

void AdbTransport::HandleIncoming(const Message& hdr, std::vector<uint8_t>& payload) {
    switch (hdr.command) {
        case A_AUTH: {
            if (hdr.arg0 != ADB_AUTH_TOKEN) break;
            if (!auth_signature_sent_.exchange(true)) {
                // First AUTH: try our existing key via a signature.
                auto sig = crypto_.SignToken(payload.data(), payload.size());
                if (!sig.empty()) {
                    SendRaw(A_AUTH, ADB_AUTH_SIGNATURE, 0, sig.data(),
                            static_cast<uint32_t>(sig.size()));
                    break;
                }
            }
            // Device didn't accept the signature — offer our public key
            // so the user can tap "Allow" (one-time, same as `adb`).
            std::string pub = crypto_.EncodePublicKeyForWire();
            SendRaw(A_AUTH, ADB_AUTH_RSAPUBLICKEY, 0,
                    reinterpret_cast<const uint8_t*>(pub.c_str()),
                    static_cast<uint32_t>(pub.size()) + 1);
            break;
        }
        case A_CNXN: {
            if (hdr.arg1 > 0) max_payload_ = std::min(hdr.arg1, MAX_PAYLOAD);
            {
                std::lock_guard<std::mutex> lk(handshake_mu_);
                handshake_done_ = true;
                handshake_ok_ = true;
            }
            handshake_cv_.notify_all();
            break;
        }
        case A_OKAY:
        case A_WRTE:
        case A_CLSE: {
            std::shared_ptr<AdbStream> stream;
            {
                std::lock_guard<std::mutex> lk(streams_mu_);
                auto it = streams_by_local_id_.find(hdr.arg1); // arg1 = our local-id
                if (it != streams_by_local_id_.end()) stream = it->second;
            }
            if (!stream) break;
            if (hdr.command == A_OKAY) {
                {
                    std::lock_guard<std::mutex> lk(stream->mu_);
                    if (stream->peer_closed_) break;
                    stream->remote_id_.store(hdr.arg0);
                    stream->write_ready_ = true;
                    stream->open_ = true;
                }
                stream->cv_.notify_all();
            } else if (hdr.command == A_WRTE) {
                uint32_t rid = stream->remote_id_.load();
                if (rid == 0 && hdr.arg0 != 0) {
                    stream->remote_id_.store(hdr.arg0);
                    rid = hdr.arg0;
                }
                bool send_ack = false;
                {
                    std::lock_guard<std::mutex> lk(stream->mu_);
                    if (stream->peer_closed_) break;
                    stream->rx_buffer_.insert(stream->rx_buffer_.end(), payload.begin(),
                                              payload.end());
                    if (stream->rx_buffer_.size() < kMaxStreamRxBufferBytes) {
                        send_ack = true;
                        stream->pending_ack_ = false;
                    } else {
                        stream->pending_ack_ = true;
                    }
                }
                stream->cv_.notify_all();
                if (send_ack) {
                    SendRaw(A_OKAY, stream->local_id_, rid, nullptr, 0);
                }
            } else { // A_CLSE
                stream->open_ = false;
                {
                    std::lock_guard<std::mutex> lk(stream->mu_);
                    stream->peer_closed_ = true;
                }
                stream->cv_.notify_all();
                std::lock_guard<std::mutex> lk(streams_mu_);
                streams_by_local_id_.erase(hdr.arg1);
            }
            break;
        }
        default:
            break;
    }
}

std::shared_ptr<AdbStream> AdbTransport::OpenStream(const std::string& destination) {
    auto stream = std::make_shared<AdbStream>();
    stream->transport_slot_ = lifetime_slot_;
    stream->local_id_ = NextLocalId();

    {
        std::lock_guard<std::mutex> lk(streams_mu_);
        if (!connected_.load()) return nullptr;
        streams_by_local_id_[stream->local_id_] = stream;
    }

    std::vector<uint8_t> dest(destination.begin(), destination.end());
    dest.push_back('\0');
    if (!SendRaw(A_OPEN, stream->local_id_, 0, dest.data(),
                 static_cast<uint32_t>(dest.size()))) {
        std::lock_guard<std::mutex> lk(streams_mu_);
        streams_by_local_id_.erase(stream->local_id_);
        return nullptr;
    }

    // Wait for OKAY (remote_id_ becomes nonzero) or CLSE (peer_closed_).
    std::unique_lock<std::mutex> lk(stream->mu_);
    bool ok = stream->cv_.wait_for(lk, std::chrono::milliseconds(kUsbTimeoutMs), [&] {
        return stream->remote_id_.load() != 0 || stream->peer_closed_;
    });
    if (!ok || stream->remote_id_.load() == 0 || stream->peer_closed_) {
        lk.unlock();
        std::lock_guard<std::mutex> slk(streams_mu_);
        streams_by_local_id_.erase(stream->local_id_);
        return nullptr;
    }
    return stream;
}

bool AdbTransport::ShellExecFireAndForget(const std::string& command) {
    auto stream = OpenStream("shell:" + command);
    if (!stream) return false;
    stream->Close();
    return true;
}

bool AdbTransport::PushFile(const std::string& remote_path, const std::vector<uint8_t>& data,
                            int mode, std::string* error) {
    auto stream = OpenStream("sync:");
    if (!stream) {
        if (error) *error = "failed to open ADB sync stream";
        return false;
    }

    auto send_block = [&](const char* id4, const uint8_t* payload, uint32_t len) {
        std::vector<uint8_t> block(8 + len);
        std::memcpy(block.data(), id4, 4);
        std::memcpy(block.data() + 4, &len, 4);
        if (len) std::memcpy(block.data() + 8, payload, len);
        return stream->Write(block.data(), block.size());
    };

    std::string path_spec = remote_path + "," + std::to_string(mode);
    if (!send_block("SEND", reinterpret_cast<const uint8_t*>(path_spec.data()),
                    static_cast<uint32_t>(path_spec.size()))) {
        if (error) *error = "sync SEND failed";
        stream->Close();
        return false;
    }

    constexpr uint32_t kChunk = 64 * 1024;
    for (size_t off = 0; off < data.size(); off += kChunk) {
        uint32_t n = static_cast<uint32_t>(std::min<size_t>(kChunk, data.size() - off));
        if (!send_block("DATA", data.data() + off, n)) {
            if (error) *error = "sync DATA write failed";
            stream->Close();
            return false;
        }
    }

    uint32_t mtime = static_cast<uint32_t>(time(nullptr));
    if (!send_block("DONE", reinterpret_cast<const uint8_t*>(&mtime), 4)) {
        if (error) *error = "sync DONE failed";
        stream->Close();
        return false;
    }

    // Expect an 8-byte "OKAY"+0 or "FAIL"+len[+msg] status block back.
    uint8_t status[8] = {0};
    size_t got = 0;
    while (got < sizeof(status)) {
        bool eof = false;
        size_t n = stream->Read(status + got, sizeof(status) - got, kUsbTimeoutMs, &eof);
        if (n == 0) break;
        got += n;
    }
    if (got >= 8 && std::memcmp(status, "FAIL", 4) == 0) {
        uint32_t msg_len = 0;
        std::memcpy(&msg_len, status + 4, 4);
        const size_t want = std::min<uint32_t>(msg_len, 512);
        std::string msg(want, '\0');
        size_t read_total = 0;
        while (read_total < want) {
            bool eof = false;
            size_t n = stream->Read(reinterpret_cast<uint8_t*>(msg.data()) + read_total,
                                    want - read_total, 500, &eof);
            if (n == 0) break;
            read_total += n;
        }
        msg.resize(read_total);
        if (error) *error = "adb push FAIL: " + msg;
        stream->Close();
        return false;
    }
    stream->Close();
    if (got >= 4 && std::memcmp(status, "OKAY", 4) == 0) {
        return true;
    }
    if (error) *error = "adb push timed out waiting for OKAY";
    return false;
}

// ---- AdbStream ----------------------------------------------------------

bool AdbStream::Write(const uint8_t* data, size_t len) {
    size_t off = 0;
    while (off < len) {
        std::shared_ptr<TransportSlot> slot;
        uint32_t rid = 0;
        {
            std::unique_lock<std::mutex> lk(mu_);
            if (!cv_.wait_for(lk, std::chrono::milliseconds(kUsbTimeoutMs), [&] {
                    return write_ready_ || !open_.load() || peer_closed_ || !transport_slot_;
                })) {
                return false;
            }
            if (!open_.load() || peer_closed_ || !transport_slot_) return false;
            rid = remote_id_.load();
            if (rid == 0) return false;
            slot = transport_slot_;
            write_ready_ = false;
        }
        std::shared_lock<std::shared_mutex> tlk(slot->mu);
        if (!slot->transport) return false;
        uint32_t max_chunk = std::max<uint32_t>(1, slot->transport->max_payload_.load());
        uint32_t chunk = static_cast<uint32_t>(std::min<size_t>(len - off, max_chunk));
        if (!slot->transport->SendRaw(A_WRTE, local_id_, rid, data + off, chunk)) {
            return false;
        }
        off += chunk;
    }
    return true;
}

size_t AdbStream::Read(uint8_t* buf, size_t maxlen, int timeout_ms, bool* out_eof) {
    if (out_eof) *out_eof = false;
    size_t n = 0;
    bool send_ack = false;
    uint32_t rid = 0;
    std::shared_ptr<TransportSlot> slot;
    {
        std::unique_lock<std::mutex> lk(mu_);
        auto pred = [this] { return !rx_buffer_.empty() || peer_closed_ || !open_.load(); };
        if (timeout_ms < 0) {
            cv_.wait(lk, pred);
        } else {
            if (!cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), pred)) {
                return 0;
            }
        }
        if (rx_buffer_.empty()) {
            if (out_eof) *out_eof = (peer_closed_ || !open_.load());
            return 0;
        }
        n = std::min(maxlen, rx_buffer_.size());
        for (size_t i = 0; i < n; ++i) {
            buf[i] = rx_buffer_.front();
            rx_buffer_.pop_front();
        }
        if (pending_ack_ && rx_buffer_.size() < kMaxStreamRxBufferBytes / 2 && open_.load() &&
            !peer_closed_ && transport_slot_) {
            pending_ack_ = false;
            send_ack = true;
            rid = remote_id_.load();
            slot = transport_slot_;
        }
    }
    if (send_ack && rid != 0 && slot) {
        std::shared_lock<std::shared_mutex> tlk(slot->mu);
        if (slot->transport) {
            slot->transport->SendRaw(A_OKAY, local_id_, rid, nullptr, 0);
        }
    }
    return n;
}

bool AdbStream::IsEof() {
    std::lock_guard<std::mutex> lk(mu_);
    return (peer_closed_ || !open_.load()) && rx_buffer_.empty();
}

void AdbStream::Close() {
    std::shared_ptr<TransportSlot> slot;
    uint32_t rid = 0;
    bool was_open = open_.exchange(false);
    {
        std::lock_guard<std::mutex> lk(mu_);
        peer_closed_ = true;
        pending_ack_ = false;
        slot = transport_slot_;
        rid = remote_id_.load();
    }
    cv_.notify_all();
    if (!slot) return;
    std::shared_lock<std::shared_mutex> tlk(slot->mu);
    if (!slot->transport) return;
    if (was_open && rid != 0) {
        slot->transport->SendRaw(A_CLSE, local_id_, rid, nullptr, 0);
    }
    std::lock_guard<std::mutex> slk(slot->transport->streams_mu_);
    slot->transport->streams_by_local_id_.erase(local_id_);
}

} // namespace adb
