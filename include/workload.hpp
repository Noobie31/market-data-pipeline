#pragma once
// Deterministic synthetic order flow + a tiny binary wire format.
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include "order_book.hpp"

namespace ll {

constexpr uint32_t kMaxPrice = 10000;  // price ticks
constexpr uint32_t kMid = 5000;

struct Op {
    uint8_t type;  // 'A' add, 'C' cancel
    Side side;
    uint32_t id, price, qty;
};

// ~70% adds, ~30% cancels. Buys cluster just below mid, sells just above, with some overlap
// so a share of orders cross the spread and actually trade.
inline std::vector<Op> make_ops(size_t n, uint32_t seed = 42) {
    std::mt19937 rng(seed);
    std::vector<Op> ops;
    ops.reserve(n);
    std::vector<uint32_t> live;
    uint32_t next_id = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!live.empty() && rng() % 100 < 30) {
            size_t k = rng() % live.size();
            ops.push_back({'C', Side::Buy, live[k], 0, 0});
            live[k] = live.back();
            live.pop_back();
        } else {
            Side s = (rng() & 1) ? Side::Buy : Side::Sell;
            int off = int(rng() % 36) - 30;  // -30 .. +5
            uint32_t p = s == Side::Buy ? kMid + off : kMid - off;
            ops.push_back({'A', s, next_id, p, uint32_t(1 + rng() % 100)});
            live.push_back(next_id++);
        }
    }
    return ops;
}

inline uint32_t count_adds(const std::vector<Op>& ops) {
    uint32_t n = 0;
    for (auto& o : ops) n += (o.type == 'A');
    return n;
}

// ---- Wire format: tightly packed, little-endian, variable length by message type. ----
#pragma pack(push, 1)
struct WireAdd    { uint8_t type; uint32_t id; uint8_t side; uint32_t price; uint32_t qty; };  // 14 B
struct WireCancel { uint8_t type; uint32_t id; };                                                // 5 B
#pragma pack(pop)

inline std::vector<uint8_t> encode(const std::vector<Op>& ops) {
    std::vector<uint8_t> buf;
    buf.reserve(ops.size() * sizeof(WireAdd));
    for (const Op& o : ops) {
        if (o.type == 'A') {
            WireAdd m{'A', o.id, uint8_t(o.side), o.price, o.qty};
            auto* p = reinterpret_cast<const uint8_t*>(&m);
            buf.insert(buf.end(), p, p + sizeof m);
        } else {
            WireCancel m{'C', o.id};
            auto* p = reinterpret_cast<const uint8_t*>(&m);
            buf.insert(buf.end(), p, p + sizeof m);
        }
    }
    return buf;
}

// Decoded message passed between threads through the queue.
struct Msg {
    uint8_t type;
    Side side;
    uint32_t id, price, qty;
    uint64_t ts;  // tick count when the feed handler pushed it
};

// Zero-copy-style parse: no strings, no allocation, just memcpy of fixed-size structs.
// Returns bytes consumed.
inline size_t parse_one(const uint8_t* p, Msg& m) {
    if (p[0] == 'A') {
        WireAdd w;
        std::memcpy(&w, p, sizeof w);
        m = {'A', Side(w.side), w.id, w.price, w.qty, 0};
        return sizeof w;
    }
    WireCancel w;
    std::memcpy(&w, p, sizeof w);
    m = {'C', Side::Buy, w.id, 0, 0, 0};
    return sizeof w;
}

}  // namespace ll
