#include <doctest.h>
#include <opus/opus.h>
#include <vector>
#include "audio/audio_decoder.h"

TEST_CASE("AudioDecoder init, invalid packet, and Opus roundtrip") {
    ssrcam::AudioDecoder dec;
    std::string err;
    REQUIRE(dec.Init(&err));

    ssrcam::RingBufferI16 rb(ssrcam::kAudioSampleRate * ssrcam::kAudioChannels);
    CHECK_FALSE(dec.DecodePacket({}, rb));

    // Encode 20ms (960 samples/ch) of silence with libopus and decode it back.
    int enc_err = 0;
    OpusEncoder* enc = opus_encoder_create(ssrcam::kAudioSampleRate, ssrcam::kAudioChannels,
                                           OPUS_APPLICATION_VOIP, &enc_err);
    REQUIRE(enc_err == OPUS_OK);
    REQUIRE(enc != nullptr);

    std::vector<int16_t> pcm_in(960 * ssrcam::kAudioChannels, 0);
    std::vector<uint8_t> opus_pkt(1024);
    int pkt_bytes = opus_encode(enc, pcm_in.data(), 960, opus_pkt.data(),
                                static_cast<opus_int32>(opus_pkt.size()));
    opus_encoder_destroy(enc);
    REQUIRE(pkt_bytes > 0);
    opus_pkt.resize(static_cast<size_t>(pkt_bytes));

    CHECK(dec.DecodePacket(opus_pkt, rb));
    CHECK(rb.AvailableToRead() == 960 * ssrcam::kAudioChannels);
}
