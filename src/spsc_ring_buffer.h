#pragma once

#include <atomic>
#include <cstddef>

template <typename T, size_t Capacity>
class SpscRingBuffer {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of two");

public:
    SpscRingBuffer() noexcept = default;

    bool push(const T& item) noexcept {
        const size_t head = write_index_.load(std::memory_order_relaxed);
        const size_t next_head = (head + 1) & mask_;
        const size_t tail = read_index_.load(std::memory_order_acquire);
        if (next_head == tail) {
            return false;
        }
        buffer_[head] = item;
        write_index_.store(next_head, std::memory_order_release);
        return true;
    }

    bool pop(T& item) noexcept {
        const size_t tail = read_index_.load(std::memory_order_relaxed);
        const size_t head = write_index_.load(std::memory_order_acquire);
        if (tail == head) {
            return false;
        }
        item = buffer_[tail];
        read_index_.store((tail + 1) & mask_, std::memory_order_release);
        return true;
    }

private:
    static constexpr size_t mask_ = Capacity - 1;
    alignas(64) std::atomic<size_t> write_index_{0};
    alignas(64) std::atomic<size_t> read_index_{0};
    T buffer_[Capacity];
};
