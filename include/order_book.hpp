#pragma once
// Fast limit order book: price-time priority matching.
//
// Why it is fast:
//   * Price levels live in a flat array indexed by price tick -> O(1) lookup, no tree walking.
//   * Orders live in a pre-allocated array (the "pool"); the order id IS the slot index,
//     so there is no hash map and no malloc/new on the hot path.
//   * Each price level is an intrusive doubly linked FIFO list threaded through the pool
//     (int32 indices instead of pointers) -> O(1) add at tail, O(1) cancel, time priority kept.
//   * best_bid / best_ask are cached; they only move by scanning to the next non-empty level.
//
// Contract: id < max_orders, price < max_price_ticks, ids are not reused while live.
#include <cstdint>
#include <vector>

namespace ll {

enum class Side : uint8_t { Buy = 0, Sell = 1 };

struct TradeStats {
    uint64_t trades = 0;
    uint64_t volume = 0;
};

class OrderBook {
public:
    static constexpr int32_t NIL = -1;

    OrderBook(uint32_t max_price_ticks, uint32_t max_orders)
        : max_price_(max_price_ticks),
          orders_(max_orders),
          bids_(max_price_ticks),
          asks_(max_price_ticks),
          best_bid_(-1),
          best_ask_(max_price_ticks) {}

    // Add a limit order. Matches against the opposite side first; any remainder rests.
    void add(uint32_t id, Side side, uint32_t price, uint32_t qty) {
        if (side == Side::Buy) {
            while (qty > 0 && best_ask_ < max_price_ && price >= best_ask_) {
                qty = fill_level(asks_[best_ask_], qty);
                while (best_ask_ < max_price_ && asks_[best_ask_].head == NIL) ++best_ask_;
            }
            if (qty > 0) {
                rest(id, Side::Buy, price, qty, bids_[price]);
                if (int32_t(price) > best_bid_) best_bid_ = int32_t(price);
            }
        } else {
            while (qty > 0 && best_bid_ >= 0 && int32_t(price) <= best_bid_) {
                qty = fill_level(bids_[best_bid_], qty);
                while (best_bid_ >= 0 && bids_[best_bid_].head == NIL) --best_bid_;
            }
            if (qty > 0) {
                rest(id, Side::Sell, price, qty, asks_[price]);
                if (price < best_ask_) best_ask_ = price;
            }
        }
    }

    // Cancel a resting order. Returns false if it is not live (already filled/cancelled).
    bool cancel(uint32_t id) {
        Order& o = orders_[id];
        if (!o.live) return false;
        Level& lv = (o.side == Side::Buy ? bids_ : asks_)[o.price];
        unlink(lv, id);
        lv.qty -= o.qty;
        o.live = false;
        if (lv.head == NIL) {
            if (o.side == Side::Buy && int32_t(o.price) == best_bid_) {
                while (best_bid_ >= 0 && bids_[best_bid_].head == NIL) --best_bid_;
            } else if (o.side == Side::Sell && o.price == best_ask_) {
                while (best_ask_ < max_price_ && asks_[best_ask_].head == NIL) ++best_ask_;
            }
        }
        return true;
    }

    int64_t best_bid() const { return best_bid_; }  // -1 if empty
    int64_t best_ask() const { return best_ask_ >= max_price_ ? -1 : int64_t(best_ask_); }
    uint64_t qty_at(Side s, uint32_t price) const {
        return (s == Side::Buy ? bids_ : asks_)[price].qty;
    }
    const TradeStats& stats() const { return stats_; }

private:
    struct Order {
        uint32_t qty = 0;
        uint32_t price = 0;
        int32_t prev = NIL;
        int32_t next = NIL;
        Side side = Side::Buy;
        bool live = false;
    };
    struct Level {
        int32_t head = NIL;
        int32_t tail = NIL;
        uint32_t qty = 0;
    };

    // Match `qty` against the FIFO queue at one level. Returns the unfilled remainder.
    uint32_t fill_level(Level& lv, uint32_t qty) {
        while (qty > 0 && lv.head != NIL) {
            Order& o = orders_[lv.head];
            uint32_t fill = qty < o.qty ? qty : o.qty;
            o.qty -= fill;
            lv.qty -= fill;
            qty -= fill;
            ++stats_.trades;
            stats_.volume += fill;
            if (o.qty == 0) {  // fully filled: pop from the head of the queue
                lv.head = o.next;
                if (lv.head != NIL) orders_[lv.head].prev = NIL;
                else lv.tail = NIL;
                o.live = false;
            }
        }
        return qty;
    }

    void rest(uint32_t id, Side side, uint32_t price, uint32_t qty, Level& lv) {
        Order& o = orders_[id];
        o.qty = qty;
        o.price = price;
        o.side = side;
        o.live = true;
        o.next = NIL;
        o.prev = lv.tail;
        if (lv.tail != NIL) orders_[lv.tail].next = int32_t(id);
        else lv.head = int32_t(id);
        lv.tail = int32_t(id);
        lv.qty += qty;
    }

    void unlink(Level& lv, uint32_t id) {
        Order& o = orders_[id];
        if (o.prev != NIL) orders_[o.prev].next = o.next; else lv.head = o.next;
        if (o.next != NIL) orders_[o.next].prev = o.prev; else lv.tail = o.prev;
    }

    uint32_t max_price_;
    std::vector<Order> orders_;
    std::vector<Level> bids_, asks_;
    int32_t best_bid_;
    uint32_t best_ask_;
    TradeStats stats_;
};

}  // namespace ll
