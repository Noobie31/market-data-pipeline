#pragma once
// Lock-free single-producer / single-consumer ring buffer.
//
// Key ideas (all of these are common interview questions):
//   * Exactly one producer thread and one consumer thread, so no CAS/locks are needed -
//     each index is written by only one side.
//   * acquire/release memory ordering: the producer's store of `tail` (release) makes the
//     written slot visible to the consumer's load of `tail` (acquire), and vice versa for `head`.
//   * head and tail sit on separate 64-byte cache lines so the two cores don't fight over one
//     line (false sharing).
//   * Each side keeps a cached copy of the other's index and only re-reads the shared atomic
//     when the queue looks full/empty -> far fewer cache-line transfers between cores.
//   * Capacity is a power of two so `index & (N-1)` replaces a modulo.
#include <atomic>
#include <cstddef>

namespace ll {

template <class T, size_t N>
class SpscQueue {
    static_assert((N & (N - 1)) == 0, "capacity must be a power of two");

public:
    bool push(const T& v) {
        const size_t t = tail_.load(std::memory_order_relaxed);
        if (t - cached_head_ == N) {
            cached_head_ = head_.load(std::memory_order_acquire);
            if (t - cached_head_ == N) return false;  // full
        }
        buf_[t & (N - 1)] = v;
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }

    bool pop(T& out) {
        const size_t h = head_.load(std::memory_order_relaxed);
        if (h == cached_tail_) {
            cached_tail_ = tail_.load(std::memory_order_acquire);
            if (h == cached_tail_) return false;  // empty
        }
        out = buf_[h & (N - 1)];
        head_.store(h + 1, std::memory_order_release);
        return true;
    }

private:
    alignas(64) std::atomic<size_t> head_{0};  // written by consumer
    alignas(64) std::atomic<size_t> tail_{0};  // written by producer
    alignas(64) size_t cached_head_ = 0;       // producer's private copy of head
    alignas(64) size_t cached_tail_ = 0;       // consumer's private copy of tail
    alignas(64) T buf_[N];
};

}  // namespace ll
