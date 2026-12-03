#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "adb/adb_transport.h"
#include "app/app_state.h"
#include "audio/audio_decoder.h"
#include "audio/audio_sink.h"
#include "audio/ring_buffer.h"
#include "stream/device_socket.h"
#include "vcam/vcam_sink.h"
#include "video/video_decoder.h"

namespace scrcpycam {

class AppController {
public:
    ~AppController();

    std::vector<adb::UsbDeviceInfo> RefreshDevices();
    bool SelectDevice(const std::string& serial, std::string* error);
    bool Start(const StreamSettings& settings, std::string* error);
    // Tears down the server connection + decode threads and restarts with
    // new settings without dropping the ADB/USB connection itself.
    bool ApplySettings(const StreamSettings& settings, std::string* error);
    void Stop();

    // Non-blocking UI wrappers that run USB/server transitions on a worker thread.
    void BeginSelectDevice(const std::string& serial);
    void BeginStart(const StreamSettings& settings);
    void BeginApplySettings(const StreamSettings& settings);
    void BeginStop();
    bool IsBusy() const { return action_busy_.load(); }

    StreamMetrics GetMetrics();

private:
    bool LaunchServerAndOpenSockets(const StreamSettings& settings, std::string* error);
    bool SelectDeviceInternal(const std::string& serial, std::string* error);
    bool StartInternal(const StreamSettings& settings, std::string* error);
    bool ApplySettingsInternal(const StreamSettings& settings, std::string* error);
    void StopStreamingInternal(); // closes sockets/threads, keeps USB connection
    void StopStreamingAndUpdateState();
    void VideoThreadLoop();
    void AudioThreadLoop();
    void SetState(AppState s);
    void SetError(const std::string& e);
    void SetStatus(const std::string& s);
    void JoinActionThread();

    template <typename Fn>
    bool DispatchAction(Fn&& fn);

    std::mutex mu_;
    AppState state_ = AppState::kDisconnected;
    std::string last_error_;

    adb::AdbTransport transport_;
    std::vector<adb::UsbDeviceInfo> devices_;
    adb::UsbDeviceInfo selected_device_;
    bool server_jar_pushed_ = false;

    StreamSettings settings_;
    bool server_pushed_ = false;
    std::atomic<bool> cancel_action_{false};
    std::atomic<bool> vcam_ready_{false};
    std::atomic<int> active_width_{0};
    std::atomic<int> active_height_{0};
    std::string audio_endpoint_name_;
    std::string status_message_;

    std::shared_ptr<adb::AdbStream> server_stream_;
    std::thread server_log_thread_;
    std::string server_log_buffer_;
    std::mutex server_log_mu_;

    std::unique_ptr<DeviceSocket> video_socket_;
    std::unique_ptr<DeviceSocket> audio_socket_;
    VideoDecoder video_decoder_;
    AudioDecoder audio_decoder_;
    std::unique_ptr<VCamSink> vcam_sink_;
    std::unique_ptr<AudioSink> audio_sink_;
    std::unique_ptr<RingBufferI16> audio_ring_;
    std::string audio_endpoint_;

    std::atomic<bool> streaming_threads_running_{false};
    std::thread video_thread_;
    std::thread audio_thread_;

    std::atomic<bool> action_busy_{false};
    std::mutex action_mu_;
    std::thread action_thread_;

    // Metrics — updated from the video thread, read from the UI thread.
    std::atomic<double> fps_{0.0};
    std::atomic<double> decode_latency_ms_{0.0};
    std::atomic<bool> using_hw_accel_{false};
};

} // namespace scrcpycam
