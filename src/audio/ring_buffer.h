#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

namespace scrcpycam {

// SPSC ring buffer: decode thread writes, audio-output thread reads.
// Sized in interleaved int16 samples (frames * channels).
class RingBufferI16 {
public:
    explicit RingBufferI16(size_t capacity_samples)
        : buf_(capacity_samples), capacity_(capacity_samples) {}

    size_t Write(const int16_t* src, size_t count) {
        size_t w = write_.load(std::memory_order_relaxed);
        size_t r = read_.load(std::memory_order_acquire);
        size_t free_space = capacity_ - (w - r);
        size_t n = std::min(count, free_space);
        for (size_t i = 0; i < n; ++i) buf_[(w + i) % capacity_] = src[i];
        write_.store(w + n, std::memory_order_release);
        return n;
    }

    size_t Read(int16_t* dst, size_t count) {
        size_t r = read_.load(std::memory_order_relaxed);
        size_t w = write_.load(std::memory_order_acquire);
        size_t available = w - r;
        size_t n = std::min(count, available);
        for (size_t i = 0; i < n; ++i) dst[i] = buf_[(r + i) % capacity_];
        read_.store(r + n, std::memory_order_release);
        if (n < count) std::fill(dst + n, dst + count, 0); // underrun -> silence pad
        return n;
    }

    // Consumer-only helper to keep latency bounded when producer clock drifts ahead.
    void TrimTo(size_t max_samples_to_keep) {
        size_t r = read_.load(std::memory_order_relaxed);
        size_t w = write_.load(std::memory_order_acquire);
        size_t available = w - r;
        if (available > max_samples_to_keep) {
            read_.store(w - max_samples_to_keep, std::memory_order_release);
        }
    }

    size_t AvailableToRead() const {
        return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire);
    }

private:
    std::vector<int16_t> buf_;
    size_t capacity_;
    std::atomic<size_t> write_{0};
    std::atomic<size_t> read_{0};
};

} // namespace scrcpycam
