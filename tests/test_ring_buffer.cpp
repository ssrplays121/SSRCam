#include <doctest.h>
#include "audio/ring_buffer.h"

TEST_CASE("RingBufferI16 write, read, wraparound, and underrun") {
    ssrcam::RingBufferI16 rb(8);
    CHECK(rb.AvailableToRead() == 0);

    const int16_t in1[] = {10, 20, 30, 40, 50};
    CHECK(rb.Write(in1, 5) == 5);
    CHECK(rb.AvailableToRead() == 5);

    int16_t out1[3] = {};
    CHECK(rb.Read(out1, 3) == 3);
    CHECK(out1[0] == 10);
    CHECK(out1[1] == 20);
    CHECK(out1[2] == 30);
    CHECK(rb.AvailableToRead() == 2);

    // Wraparound write
    const int16_t in2[] = {60, 70, 80, 90, 100, 110, 120};
    CHECK(rb.Write(in2, 7) == 6); // capacity 8, 2 already present -> 6 fit
    CHECK(rb.AvailableToRead() == 8);

    // Underrun silence padding
    int16_t out2[10] = {99, 99, 99, 99, 99, 99, 99, 99, 99, 99};
    CHECK(rb.Read(out2, 10) == 8);
    CHECK(out2[0] == 40);
    CHECK(out2[7] == 110);
    CHECK(out2[8] == 0);
    CHECK(out2[9] == 0);
}

TEST_CASE("RingBufferI16 TrimTo keeps bounded tail") {
    ssrcam::RingBufferI16 rb(16);
    const int16_t data[] = {1, 2, 3, 4, 5, 6, 7, 8};
    REQUIRE(rb.Write(data, 8) == 8);
    rb.TrimTo(3);
    CHECK(rb.AvailableToRead() == 3);

    int16_t out[3] = {};
    CHECK(rb.Read(out, 3) == 3);
    CHECK(out[0] == 6);
    CHECK(out[1] == 7);
    CHECK(out[2] == 8);
}

TEST_CASE("RingBufferI16 zero-capacity safety and frame-aligned TrimTo") {
    ssrcam::RingBufferI16 empty(0);
    const int16_t src[] = {1, 2};
    int16_t dst[] = {9, 9};
    CHECK(empty.Write(src, 2) == 0);
    CHECK(empty.Read(dst, 2) == 0);
    CHECK(dst[0] == 0);
    CHECK(dst[1] == 0);

    ssrcam::RingBufferI16 stereo(16);
    const int16_t frames[] = {1, 10, 2, 20, 3, 30, 4, 40, 5, 50};
    REQUIRE(stereo.Write(frames, 10) == 10);
    // Asking to keep 3 samples with alignment=2 drops 6 (keeps 4 = 2 stereo pairs).
    stereo.TrimTo(3, 2);
    CHECK(stereo.AvailableToRead() == 4);
    int16_t out[4] = {};
    CHECK(stereo.Read(out, 4) == 4);
    CHECK(out[0] == 4);
    CHECK(out[1] == 40);
    CHECK(out[2] == 5);
    CHECK(out[3] == 50);
}
