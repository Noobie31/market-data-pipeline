#include <cstdint>
#include <cstdio>
#include <memory>
#include <thread>

#include "spsc_queue.hpp"
#include "workload.hpp"

using namespace ll;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

// Encode -> parse must reproduce every message exactly and consume every byte.
static void test_wire_roundtrip() {
    auto ops = make_ops(10'000);
    auto bytes = encode(ops);
    const uint8_t* p = bytes.data();
    for (const Op& o : ops) {
        Msg m;
        p += parse_one(p, m);
        CHECK(m.type == o.type && m.id == o.id);
        if (o.type == 'A') CHECK(m.price == o.price && m.qty == o.qty && m.side == o.side);
    }
    CHECK(p == bytes.data() + bytes.size());
}

// Single thread: FIFO order, full/empty detection at the exact capacity.
static void test_spsc_single_thread() {
    auto q = std::make_unique<SpscQueue<uint64_t, 8>>();
    uint64_t v = 0;
    CHECK(!q->pop(v));  // empty
    for (uint64_t i = 0; i < 8; ++i) CHECK(q->push(i));
    CHECK(!q->push(99));  // full at capacity
    for (uint64_t i = 0; i < 8; ++i) {
        CHECK(q->pop(v));
        CHECK(v == i);  // FIFO
    }
    CHECK(!q->pop(v));
    CHECK(q->push(7) && q->pop(v) && v == 7);  // reusable after wrap-around
}

// Two threads: every value arrives exactly once and in order, even with a tiny queue
// that forces constant full/empty transitions.
static void test_spsc_two_threads() {
    constexpr uint64_t N = 2'000'000;
    auto q = std::make_unique<SpscQueue<uint64_t, 1024>>();
    bool in_order = true;
    std::thread consumer([&] {
        uint64_t v = 0;
        for (uint64_t expect = 0; expect < N; ++expect) {
            while (!q->pop(v)) {}
            if (v != expect) { in_order = false; return; }
        }
    });
    std::thread producer([&] {
        for (uint64_t i = 0; i < N; ++i)
            while (!q->push(i)) {}
    });
    producer.join();
    consumer.join();
    CHECK(in_order);
}

int main() {
    test_wire_roundtrip();
    test_spsc_single_thread();
    test_spsc_two_threads();
    if (failures == 0) std::printf("All tests passed.\n");
    return failures == 0 ? 0 : 1;
}
