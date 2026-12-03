#include "audio_decoder.h"

namespace scrcpycam {

AudioDecoder::~AudioDecoder() { Shutdown(); }

bool AudioDecoder::Init(std::string* error) {
    int err = 0;
    dec_ = opus_decoder_create(kAudioSampleRate, kAudioChannels, &err);
    if (err != OPUS_OK || !dec_) {
        if (error) *error = std::string("opus_decoder_create failed: ") + opus_strerror(err);
        return false;
    }
    scratch_.resize(static_cast<size_t>(kOpusMaxFrameSamples) * kAudioChannels);
    return true;
}

bool AudioDecoder::DecodePacket(const std::vector<uint8_t>& opus_packet, RingBufferI16& out) {
    if (!dec_ || opus_packet.empty()) return false;
    int samples = opus_decode(dec_, opus_packet.data(), static_cast<int>(opus_packet.size()),
                              scratch_.data(), kOpusMaxFrameSamples, 0);
    if (samples < 0) return false; // corrupt packet — drop and keep streaming
    out.Write(scratch_.data(), static_cast<size_t>(samples) * kAudioChannels);
    return true;
}

void AudioDecoder::Shutdown() {
    if (dec_) { opus_decoder_destroy(dec_); dec_ = nullptr; }
}

} // namespace scrcpycam

