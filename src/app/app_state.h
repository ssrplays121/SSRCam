#pragma once
#include <cstdint>
#include <string>

namespace scrcpycam {

enum class AppState {
    kDisconnected,
    kConnecting,
    kStarting,
    kReady,
    kStreaming,
    kReInitializing,
    kStopped,
};

enum class CameraFacing { kBack, kFront };

struct Resolution {
    int width;
    int height;
    std::string Label() const { return std::to_string(width) + "x" + std::to_string(height); }
};

struct StreamSettings {
    std::string device_serial;
    CameraFacing facing = CameraFacing::kBack;
    Resolution resolution{1920, 1080};
    int fps = 30;
    bool enable_audio = true;
    std::string audio_endpoint_id;
    bool hw_accel = true;
};

struct StreamMetrics {
    AppState state = AppState::kDisconnected;
    double fps = 0.0;
    double decode_latency_ms = 0.0;
    double total_latency_ms = 0.0;
    bool using_hw_accel = false;
    bool busy = false;
    bool usb_connected = false;
    bool vcam_ready = false;
    int active_width = 0;
    int active_height = 0;
    std::string audio_endpoint;
    std::string audio_endpoint_name;
    std::string status_message;
    std::string last_error;
};

} // namespace scrcpycam
