#include "audio_sink.h"
#include "audio_decoder.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <pulse/error.h>
#include <pulse/simple.h>
#include <thread>
#include <vector>

namespace scrcpycam {
namespace {

class LinuxAudioSink : public AudioSink {
public:
    std::string EndpointName() const override { return "Scrcpy_Microphone (PulseAudio)"; }

    bool Start(RingBufferI16& source, std::string* error) override {
        int rc = std::system(
            "pactl load-module module-null-sink sink_name=ScrcpySink "
            "sink_properties=device.description='Scrcpy_Virtual_Mic'");
        if (rc != 0) {
            if (error) *error = "pactl load-module (null-sink) failed";
            return false;
        }
        rc = std::system(
            "pactl load-module module-remap-source master=ScrcpySink.monitor "
            "source_name=ScrcpyMicInput "
            "source_properties=device.description='Scrcpy_Microphone'");
        if (rc != 0) {
            std::system("pactl unload-module module-null-sink");
            if (error) *error = "pactl load-module (remap-source) failed";
            return false;
        }
        sink_loaded_ = true;
        remap_loaded_ = true;

        pa_sample_spec spec{};
        spec.format = PA_SAMPLE_S16LE;
        spec.rate = kAudioSampleRate;
        spec.channels = kAudioChannels;

        int pa_err = 0;
        pa_ = pa_simple_new(nullptr, "ScrcpyCam", PA_STREAM_PLAYBACK, "ScrcpySink",
                            "scrcpy microphone", &spec, nullptr, nullptr, &pa_err);
        if (!pa_) {
            if (error) *error = std::string("pa_simple_new failed: ") + pa_strerror(pa_err);
            return false;
        }

        source_ = &source;
        running_ = true;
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
        if (remap_loaded_) std::system("pactl unload-module module-remap-source");
        if (sink_loaded_) std::system("pactl unload-module module-null-sink");
        remap_loaded_ = false;
        sink_loaded_ = false;
    }

private:
    void WriteLoop() {
        constexpr size_t kChunkFrames = 480; // 10ms @ 48kHz
        std::vector<int16_t> scratch(kChunkFrames * kAudioChannels);
        while (running_) {
            source_->Read(scratch.data(), scratch.size());
            int pa_err = 0;
            pa_simple_write(pa_, scratch.data(), scratch.size() * sizeof(int16_t), &pa_err);
        }
    }

    pa_simple* pa_ = nullptr;
    RingBufferI16* source_ = nullptr;
    bool sink_loaded_ = false;
    bool remap_loaded_ = false;
    std::atomic<bool> running_{false};
    std::thread write_thread_;
};

} // namespace

std::vector<AudioEndpointInfo> AudioSink::EnumerateOutputEndpoints() {
    return {{"default", "Scrcpy_Microphone (PulseAudio)", true}};
}

std::unique_ptr<AudioSink> AudioSink::Create() { return std::make_unique<LinuxAudioSink>(); }

} // namespace scrcpycam
