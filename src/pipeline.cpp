// Project 2: binary feed parser -> lock-free SPSC queue -> order book, on two pinned threads.
//
//   [feed thread]  parse bytes -> Msg, stamp time -> push  ==SPSC==>  [book thread]  pop -> apply
//
// Mode A (rate=0):   producer goes flat out -> measures max throughput.
// Mode B (rate=R):   producer paced at R msgs/sec -> measures latency (push -> book updated)
//                    without queue backlog distorting the numbers.
#include <pthread.h>
#include <sched.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

#include "order_book.hpp"
#include "spsc_queue.hpp"
#include "timing.hpp"
#include "workload.hpp"

using namespace ll;

static void pin_to_core(int core) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    if (pthread_setaffinity_np(pthread_self(), sizeof set, &set) != 0)
        std::fprintf(stderr, "note: could not pin to core %d\n", core);
}

using Queue = SpscQueue<Msg, 1 << 16>;

static void run(const std::vector<uint8_t>& stream, size_t n_msgs, uint32_t max_orders,
                double rate, bool print_latency) {
    auto q = std::make_unique<Queue>();
    auto book = std::make_unique<OrderBook>(kMaxPrice, max_orders);
    std::vector<uint32_t> lat(n_msgs);
    std::atomic<bool> go{false};
    uint64_t t_start = 0, t_end = 0;
    const unsigned cores = std::thread::hardware_concurrency();

    std::thread consumer([&] {
        if (cores >= 2) pin_to_core(1);
        while (!go.load(std::memory_order_acquire)) {}
        Msg m;
        for (size_t i = 0; i < n_msgs; ++i) {
            while (!q->pop(m)) {}  // busy-spin: no syscalls, no sleeping, lowest latency
            if (m.type == 'A') book->add(m.id, m.side, m.price, m.qty);
            else book->cancel(m.id);
            lat[i] = uint32_t(now_ticks() - m.ts);
        }
        t_end = steady_ns();
    });

    std::thread producer([&] {
        if (cores >= 2) pin_to_core(0);
        const double interval = rate > 0 ? ticks_per_ns() * 1e9 / rate : 0.0;  // ticks between msgs
        go.store(true, std::memory_order_release);
        t_start = steady_ns();
        const uint64_t base = now_ticks();
        const uint8_t* p = stream.data();
        for (size_t i = 0; i < n_msgs; ++i) {
            Msg m;
            p += parse_one(p, m);
            if (rate > 0) {
                uint64_t due = base + uint64_t(double(i) * interval);
                while (now_ticks() < due) {}
            }
            m.ts = now_ticks();
            while (!q->push(m)) {}
        }
    });

    producer.join();
    consumer.join();

    double secs = double(t_end - t_start) / 1e9;
    if (!print_latency) {
        std::printf("Throughput mode (unpaced): %zu msgs in %.3f s = %.2f M msgs/sec (%.0f ns/msg end-to-end)\n",
                    n_msgs, secs, double(n_msgs) / secs / 1e6, secs * 1e9 / double(n_msgs));
    } else {
        auto p = percentiles_ns(lat);
        std::printf("Latency mode (paced at %.1f M msgs/sec): push -> book updated\n", rate / 1e6);
        std::printf("  p50=%.0f ns  p99=%.0f ns  p99.9=%.0f ns  max=%.0f ns\n", p.p50, p.p99, p.p999, p.max);
    }
    std::printf("  book: trades=%llu volume=%llu best_bid=%lld best_ask=%lld\n",
                (unsigned long long)book->stats().trades, (unsigned long long)book->stats().volume,
                (long long)book->best_bid(), (long long)book->best_ask());
}

int main(int argc, char** argv) {
    size_t n = argc > 1 ? size_t(std::atoll(argv[1])) : 2'000'000;
    double rate = argc > 2 ? std::atof(argv[2]) : 500'000.0;
    auto ops = make_ops(n);
    auto stream = encode(ops);
    uint32_t max_orders = count_adds(ops);
    std::printf("Stream: %zu messages, %zu bytes on the wire\n", n, stream.size());
    std::printf("Cores available: %u (threads pinned to 0 and 1 when possible)\n\n",
                std::thread::hardware_concurrency());
    (void)ticks_per_ns();  // calibrate clock before timing anything

    run(stream, n, max_orders, 0.0, false);
    std::printf("\n");
    // Latency run: keep it ~2 s regardless of rate.
    size_t n_lat = std::min(n, size_t(rate * 2));
    run(stream, n_lat, max_orders, rate, true);
    return 0;
}
