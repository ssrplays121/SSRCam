#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <opus/opus.h>

#include "audio/ring_buffer.h"

namespace scrcpycam {

constexpr int kAudioSampleRate = 48000;
constexpr int kAudioChannels = 2;
constexpr int kOpusMaxFrameSamples = 5760; // 120ms @ 48kHz, opus's own max

class AudioDecoder {
public:
    ~AudioDecoder();
    bool Init(std::string* error);
    // Decodes one Opus packet and pushes interleaved PCM16 into `out`.
    bool DecodePacket(const std::vector<uint8_t>& opus_packet, RingBufferI16& out);
    void Shutdown();

private:
    OpusDecoder* dec_ = nullptr;
    std::vector<int16_t> scratch_;
};

} // namespace scrcpycam

