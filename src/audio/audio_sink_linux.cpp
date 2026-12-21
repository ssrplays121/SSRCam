#include "audio_sink.h"
#include "audio_decoder.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <pulse/error.h>
#include <pulse/simple.h>
#include <string>
#include <thread>
#include <vector>

namespace ssrcam {
namespace {

int LoadPulseModule(const char* cmd) {
    FILE* pipe = popen(cmd, "r");
    if (!pipe) return -1;
    char buf[64] = {};
    char* line = std::fgets(buf, sizeof(buf), pipe);
    int rc = pclose(pipe);
    if (rc != 0 || !line) return -1;
    char* end = nullptr;
    long id = std::strtol(buf, &end, 10);
    if (end == buf || id < 0) return -1;
    return static_cast<int>(id);
}

void UnloadPulseModule(int module_id) {
    if (module_id < 0) return;
    char cmd[64] = {};
    std::snprintf(cmd, sizeof(cmd), "pactl unload-module %d", module_id);
    int rc = std::system(cmd);
    (void)rc;
}

class LinuxAudioSink : public AudioSink {
public:
    ~LinuxAudioSink() override { Stop(); }

    std::string EndpointName() const override { return "SSRCam Microphone"; }
    bool IsHealthy() const override { return healthy_.load(); }
    std::string LastError() const override {
        std::lock_guard<std::mutex> lk(err_mu_);
        return last_error_;
    }

    bool Start(RingBufferI16& source, std::string* error) override {
        Stop();
        {
            std::lock_guard<std::mutex> lk(err_mu_);
            last_error_.clear();
        }

        null_sink_module_id_ = LoadPulseModule(
            "pactl load-module module-null-sink sink_name=SSRCamSink "
            "sink_properties=device.description='SSRCam_Virtual_Mic'");
        if (null_sink_module_id_ < 0) {
            if (error) *error = "pactl load-module (null-sink) failed";
            return false;
        }
        remap_source_module_id_ = LoadPulseModule(
            "pactl load-module module-remap-source master=SSRCamSink.monitor "
            "source_name=SSRCamMicInput "
            "source_properties=device.description='SSRCam Microphone'");
        if (remap_source_module_id_ < 0) {
            UnloadPulseModule(null_sink_module_id_);
            null_sink_module_id_ = -1;
            if (error) *error = "pactl load-module (remap-source) failed";
            return false;
        }

        pa_sample_spec spec{};
        spec.format = PA_SAMPLE_S16LE;
        spec.rate = kAudioSampleRate;
        spec.channels = kAudioChannels;

        int pa_err = 0;
        pa_ = pa_simple_new(nullptr, "ssrcam", PA_STREAM_PLAYBACK, "SSRCamSink",
                            "SSRCam Microphone", &spec, nullptr, nullptr, &pa_err);
        if (!pa_) {
            if (error) *error = std::string("pa_simple_new failed: ") + pa_strerror(pa_err);
            Stop();
            return false;
        }

        source_ = &source;
        running_ = true;
        healthy_ = true;
        write_thread_ = std::thread(&LinuxAudioSink::WriteLoop, this);
        return true;
    }

    void Stop() override {
        running_ = false;
        if (write_thread_.joinable()) write_thread_.join();
        if (pa_) {
            pa_simple_free(pa_);
            pa_ = nullptr;
        }
        if (remap_source_module_id_ >= 0) {
            UnloadPulseModule(remap_source_module_id_);
            remap_source_module_id_ = -1;
        }
        if (null_sink_module_id_ >= 0) {
            UnloadPulseModule(null_sink_module_id_);
            null_sink_module_id_ = -1;
        }
        healthy_ = false;
    }

private:
    void WriteLoop() {
        constexpr size_t kChunkFrames = 480; // 10ms @ 48kHz
        constexpr size_t kMaxLatencySamples = kAudioSampleRate * kAudioChannels / 10; // 100ms
        constexpr size_t kTargetSamples = kAudioSampleRate * kAudioChannels / 40;     // 25ms
        std::vector<int16_t> scratch(kChunkFrames * kAudioChannels);
        while (running_) {
            if (source_->AvailableToRead() > kMaxLatencySamples) {
                source_->TrimTo(kTargetSamples, kAudioChannels);
            }
            source_->Read(scratch.data(), scratch.size());
            int pa_err = 0;
            if (pa_simple_write(pa_, scratch.data(), scratch.size() * sizeof(int16_t), &pa_err) <
                0) {
                std::lock_guard<std::mutex> lk(err_mu_);
                last_error_ = std::string("pa_simple_write failed: ") + pa_strerror(pa_err);
                healthy_ = false;
                break;
            }
        }
    }

    pa_simple* pa_ = nullptr;
    RingBufferI16* source_ = nullptr;
    int null_sink_module_id_ = -1;
    int remap_source_module_id_ = -1;
    std::atomic<bool> running_{false};
    std::atomic<bool> healthy_{false};
    mutable std::mutex err_mu_;
    std::string last_error_;
    std::thread write_thread_;
};

} // namespace

std::vector<AudioEndpointInfo> AudioSink::EnumerateOutputEndpoints() {
    return {{"default", "SSRCam Microphone", true}};
}

std::unique_ptr<AudioSink> AudioSink::Create() { return std::make_unique<LinuxAudioSink>(); }

} // namespace ssrcam
