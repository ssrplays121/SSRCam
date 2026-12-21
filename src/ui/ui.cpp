#include "ui.h"

#include <chrono>
#include <imgui.h>
#include <iterator>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#endif

namespace ssrcam {

namespace {
#if defined(_WIN32)
std::wstring GetExeRelativeScriptPath(const wchar_t* rel_path) {
    std::wstring exe_path(MAX_PATH, L'\0');
    while (true) {
        DWORD n = GetModuleFileNameW(nullptr, exe_path.data(), static_cast<DWORD>(exe_path.size()));
        if (n == 0) return rel_path;
        if (n < exe_path.size()) {
            exe_path.resize(n);
            break;
        }
        if (exe_path.size() >= 32768) return rel_path;
        exe_path.resize(exe_path.size() * 2);
    }
    size_t slash = exe_path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return rel_path;
    return exe_path.substr(0, slash + 1) + rel_path;
}

bool DetectVirtualAudio() {
    for (const auto& ep : AudioSink::EnumerateOutputEndpoints()) {
        if (ep.is_virtual) return true;
    }
    return false;
}
#endif

const Resolution kResolutionOptions[] = {{1280, 720}, {1920, 1080}, {3840, 2160}};
const int kFpsOptions[] = {0, 24, 30, 60};

std::string FpsLabel(int fps) {
    return fps == 0 ? "Auto (Camera Default)" : (std::to_string(fps) + " FPS");
}

const char* StateLabel(AppState s) {
    switch (s) {
        case AppState::kDisconnected: return "DISCONNECTED";
        case AppState::kConnecting: return "CONNECTING...";
        case AppState::kStarting: return "STARTING...";
        case AppState::kReady: return "READY";
        case AppState::kStreaming: return "ACTIVE";
        case AppState::kReInitializing: return "RE-INITIALIZING";
        case AppState::kStopped: return "STOPPED";
    }
    return "?";
}
} // namespace

void DrawControlPanel(AppController& controller) {
    static std::vector<adb::UsbDeviceInfo> devices;
    static int selected_device_idx = -1;
    static StreamSettings settings;
    static int resolution_idx = 1; // 1080p default
    static int fps_idx = 2;        // 30fps default
    static bool devices_loaded = false;

    auto sync_selection_after_refresh = [&]() {
        selected_device_idx = -1;
        if (settings.device_serial.empty()) return;
        for (int i = 0; i < static_cast<int>(devices.size()); ++i) {
            if (devices[i].serial == settings.device_serial) {
                selected_device_idx = i;
                break;
            }
        }
    };

    if (!devices_loaded) {
        devices = controller.RefreshDevices();
        sync_selection_after_refresh();
        devices_loaded = true;
    }

    StreamMetrics metrics = controller.GetMetrics();
    bool ui_locked = metrics.busy || metrics.state == AppState::kConnecting ||
                     metrics.state == AppState::kStarting ||
                     metrics.state == AppState::kReInitializing;

    ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(860, 580), ImGuiCond_FirstUseEver);
    ImGui::Begin("SSRCam - Ultra-Low Latency VCam");

    ImGui::SeparatorText("Device Selection");
    std::string preview = (selected_device_idx >= 0 &&
                           selected_device_idx < static_cast<int>(devices.size()))
                              ? devices[selected_device_idx].display_name
                              : (devices.empty() ? "(no ADB USB device detected)"
                                                 : "(select a device)");
    ImGui::BeginDisabled(ui_locked);
    if (ImGui::BeginCombo("Target Device", preview.c_str())) {
        for (int i = 0; i < static_cast<int>(devices.size()); ++i) {
            bool sel = (i == selected_device_idx);
            if (ImGui::Selectable(devices[i].display_name.c_str(), sel)) {
                selected_device_idx = i;
                settings.device_serial = devices[i].serial;
                controller.BeginSelectDevice(devices[i].serial);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh")) {
        devices = controller.RefreshDevices();
        sync_selection_after_refresh();
    }
    ImGui::EndDisabled();

    ImGui::Text("Status: [%s]  |  USB Transport: Direct", StateLabel(metrics.state));

    ImGui::SeparatorText("Video Configuration");
    ImGui::BeginDisabled(ui_locked);
    int facing_idx = settings.facing == CameraFacing::kBack ? 0 : 1;
    if (ImGui::RadioButton("Back / Main Sensor", facing_idx == 0)) facing_idx = 0;
    ImGui::SameLine();
    if (ImGui::RadioButton("Front / Selfie", facing_idx == 1)) facing_idx = 1;
    settings.facing = facing_idx == 0 ? CameraFacing::kBack : CameraFacing::kFront;

    if (ImGui::BeginCombo("Resolution", kResolutionOptions[resolution_idx].Label().c_str())) {
        for (int i = 0; i < static_cast<int>(std::size(kResolutionOptions)); ++i) {
            bool sel = (i == resolution_idx);
            if (ImGui::Selectable(kResolutionOptions[i].Label().c_str(), sel)) resolution_idx = i;
        }
        ImGui::EndCombo();
    }
    settings.resolution = kResolutionOptions[resolution_idx];

    if (ImGui::BeginCombo("Frame Rate", FpsLabel(kFpsOptions[fps_idx]).c_str())) {
        for (int i = 0; i < static_cast<int>(std::size(kFpsOptions)); ++i) {
            bool sel = (i == fps_idx);
            if (ImGui::Selectable(FpsLabel(kFpsOptions[i]).c_str(), sel)) fps_idx = i;
        }
        ImGui::EndCombo();
    }
    settings.fps = kFpsOptions[fps_idx];
    ImGui::Checkbox("Prefer Hardware H.264 Decode (D3D11VA / VAAPI)", &settings.hw_accel);
    ImGui::EndDisabled();
    ImGui::Text("Virtual Camera Target: SSRCam Camera (NV12)");

    ImGui::SeparatorText("Audio Configuration");
    ImGui::BeginDisabled(ui_locked);
    ImGui::Checkbox("Enable Device Microphone", &settings.enable_audio);
    ImGui::EndDisabled();
    ImGui::Text("Sample Rate: 48000 Hz | Channels: 2 (Stereo) | Output: %s",
                metrics.audio_endpoint.empty() ? "SSRCam Microphone (auto-detect)"
                                               : metrics.audio_endpoint.c_str());
#if defined(_WIN32)
    static bool has_virtual_audio = DetectVirtualAudio();
    static auto last_audio_check = std::chrono::steady_clock::now();
    if (!has_virtual_audio && settings.enable_audio) {
        auto now = std::chrono::steady_clock::now();
        if (now - last_audio_check > std::chrono::seconds(2)) {
            has_virtual_audio = DetectVirtualAudio();
            last_audio_check = now;
        }
    }
    if (!has_virtual_audio && settings.enable_audio) {
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.35f, 1.0f),
                           "No virtual microphone driver detected.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Install Audio Driver (UAC)")) {
            std::wstring script_path = GetExeRelativeScriptPath(L"scripts\\install_audio_driver.ps1");
            std::wstring params = L"-ExecutionPolicy Bypass -File \"" + script_path + L"\"";
            ShellExecuteW(nullptr, L"open", L"powershell.exe", params.c_str(), nullptr,
                          SW_SHOWNORMAL);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Re-check")) {
            has_virtual_audio = DetectVirtualAudio();
            last_audio_check = std::chrono::steady_clock::now();
        }
    }
#endif

    ImGui::SeparatorText("Real-Time Metrics & Status");
    ImGui::Text("State: %s | FPS: %.1f | Decode + Push: %.1fms", StateLabel(metrics.state),
                metrics.fps, metrics.decode_latency_ms);
    ImGui::Text("HW Accel: %s", metrics.using_hw_accel ? "yes" : "no (software decode)");
    if (!metrics.status_message.empty()) {
        ImGui::Text("Info: %s", metrics.status_message.c_str());
    }
    if (!metrics.last_error.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "Status / Error: %s",
                           metrics.last_error.c_str());
    }

    ImGui::Separator();
    bool is_connected = (metrics.state == AppState::kReady || metrics.state == AppState::kStopped);
    bool can_start = !ui_locked && is_connected;
    bool can_stop = !ui_locked && metrics.state == AppState::kStreaming;
    bool can_apply = !ui_locked && metrics.state == AppState::kStreaming;

    ImGui::BeginDisabled(!can_start);
    if (ImGui::Button("START VIRTUAL CAM")) {
        controller.BeginStart(settings);
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!can_stop);
    if (ImGui::Button("STOP")) {
        controller.BeginStop();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!can_apply);
    if (ImGui::Button("APPLY & RESTART SERVER")) {
        controller.BeginApplySettings(settings);
    }
    ImGui::EndDisabled();

    ImGui::End();
}

} // namespace ssrcam
