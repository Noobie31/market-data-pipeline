# market-data-pipeline

A C++20 low-latency market-data pipeline: a zero-copy binary feed parser and a lock-free SPSC ring buffer
connecting two pinned threads, with the messages applied to a limit order book.

```
[feed thread]  parse bytes -> Msg, stamp time -> push  ==SPSC queue==>  [book thread]  pop -> update order book
```

Companion project: [limit-order-book](https://github.com/Noobie31/limit-order-book). The file
`include/order_book.hpp` here is a copy of that book, vendored so this repo builds on its own.

## Build and run

```bash
cmake -S . -B build && cmake --build build
./build/test_pipeline                              # wire format round trip + queue correctness (1 and 2 threads)
./build/pipeline [num_msgs] [rate_msgs_per_sec]    # throughput run, then a paced latency run
```

## Design

- **Wire format** (`include/workload.hpp`): variable-length packed binary messages (add = 14 bytes, cancel = 5 bytes),
  parsed with `memcpy` into fixed structs. No strings and no allocation.
- **`SpscQueue`** (`include/spsc_queue.hpp`): single-producer/single-consumer ring buffer.
  - `acquire`/`release` atomics: the producer's store of `tail` makes the written slot visible to the consumer.
  - `head` and `tail` on separate cache lines to avoid false sharing.
  - Each side caches the other side's index and re-reads the shared atomic only when the queue looks full or empty.
  - Power-of-two capacity, so `index & (N-1)` replaces a modulo.
- **Threads** (`src/pipeline.cpp`): both threads busy-spin and are pinned to separate cores, so there are no syscalls
  and no scheduler wake-ups on the hot path.
- **Two measurement modes**: unpaced (maximum throughput) and paced at a fixed message rate. Latency is measured only
  when paced, because at full speed the queue fills and you would be measuring queue depth instead of latency.
- **Timestamps**: `rdtsc`, calibrated against `steady_clock`.

## Tests

`tests/test_pipeline.cpp` checks that every message survives an encode/parse round trip, that the queue is FIFO with
exact full/empty detection, and that two threads pushing and popping 2M values through a 1024-slot queue see every
value exactly once and in order.

## Results

> Measured on a shared 2-vCPU cloud VM (not bare metal). Re-run on your own hardware; tail latency in particular will differ.

| Metric | Result |
|---|---|
| CPU / OS | Intel Xeon @ 2.10 GHz (2 vCPU cloud VM), Ubuntu 24.04, g++ 13.3 with `-O3 -march=native` |
| Throughput | ~12-13M msgs/sec end-to-end (2 pinned threads) |
| Latency p50 at 500k msgs/sec | ~330 ns (push to book updated) |
| Latency tail (p99) | not stable on this VM (tens of microseconds to ~1 ms between runs): hypervisor scheduling, no isolated cores |

## Honest limitations
- Synthetic order flow and a custom wire format, not real exchange data or real NASDAQ ITCH.
- Single producer, single consumer, single instrument.
- A real setup would use isolated cores (`isolcpus`, `nohz_full`), disabled frequency scaling, and a real-time kernel.

## Next steps
- Parse the real NASDAQ ITCH 5.0 sample files and replay them.
- UDP multicast receiver with kernel-bypass experiments.
- `perf stat` / flamegraph analysis (cache misses, branch mispredicts) of the hot path.
