#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "bsn/clock.hpp"
#include "bsn/transport.hpp"
#include "test_util.hpp"

namespace bsn_test {

/// Per-direction fault probabilities in parts per million (1,000,000 = always).
struct FaultConfig {
  std::uint32_t drop_ppm = 0;
  std::uint32_t duplicate_ppm = 0;
  std::uint32_t reorder_ppm = 0;
  std::uint32_t corrupt_ppm = 0;
  std::uint32_t delay_ms = 10;
};

struct LinkStats {
  std::uint32_t sent = 0;
  std::uint32_t dropped = 0;
  std::uint32_t duplicated = 0;
  std::uint32_t reordered = 0;
  std::uint32_t corrupted = 0;
  std::uint32_t delivered = 0;
};

/// Manually advanced clock.
class FakeClock final : public bsn::Clock {
 public:
  std::uint32_t now_ms() const noexcept override { return now_; }
  void advance(std::uint32_t ms) { now_ += ms; }
  void set(std::uint32_t ms) { now_ = ms; }

 private:
  std::uint32_t now_ = 0;
};

/// Deterministic two-sided lossy link. Faults per packet, in order: drop, corrupt one bit,
/// schedule at now + delay (reorder adds 1..3 x delay; duplicate schedules a second copy with
/// its own extra delay).
class FaultyLink {
 public:
  using Deliver = std::function<void(const std::uint8_t*, std::size_t)>;

  FaultyLink(std::uint64_t seed, const bsn::Clock& clock, FaultConfig a_to_b, FaultConfig b_to_a)
      : rng_(seed), clock_(clock), cfg_{a_to_b, b_to_a}, side_a_(*this, 0), side_b_(*this, 1) {}

  FaultyLink(const FaultyLink&) = delete;
  FaultyLink& operator=(const FaultyLink&) = delete;

  bsn::Transport& side_a() { return side_a_; }  // writes from A travel to B
  bsn::Transport& side_b() { return side_b_; }

  /// Delivers every packet due at clock.now_ms(), in due-time then insertion order.
  void deliver(const Deliver& to_a, const Deliver& to_b) {
    const std::uint64_t now = clock_.now_ms();
    std::vector<Packet> due;
    std::vector<Packet> rest;
    for (Packet& p : queue_) {
      (p.due <= now ? due : rest).push_back(std::move(p));
    }
    queue_ = std::move(rest);
    std::stable_sort(due.begin(), due.end(), [](const Packet& x, const Packet& y) {
      return x.due != y.due ? x.due < y.due : x.order < y.order;
    });
    for (const Packet& p : due) {
      ++stats_[p.dir].delivered;
      const Deliver& cb = (p.dir == 0) ? to_b : to_a;
      if (cb) {
        cb(p.bytes.data(), p.bytes.size());
      }
    }
  }

  const LinkStats& stats_a_to_b() const { return stats_[0]; }
  const LinkStats& stats_b_to_a() const { return stats_[1]; }

 private:
  struct Packet {
    std::uint64_t due;
    std::uint64_t order;
    std::size_t dir;
    std::vector<std::uint8_t> bytes;
  };

  class Side final : public bsn::Transport {
   public:
    Side(FaultyLink& link, std::size_t dir) : link_(link), dir_(dir) {}
    bool write(const std::uint8_t* data, std::size_t len) noexcept override {
      link_.send(dir_, data, len);
      return true;
    }

   private:
    FaultyLink& link_;
    std::size_t dir_;
  };

  bool roll(std::uint32_t ppm) { return rng_.below(1'000'000) < ppm; }

  void send(std::size_t dir, const std::uint8_t* data, std::size_t len) {
    const FaultConfig& cfg = cfg_[dir];
    LinkStats& st = stats_[dir];
    ++st.sent;
    if (roll(cfg.drop_ppm)) {
      ++st.dropped;
      return;
    }
    std::vector<std::uint8_t> bytes(data, data + len);
    if (roll(cfg.corrupt_ppm) && len > 0) {
      const std::uint64_t bit = rng_.below(static_cast<std::uint64_t>(len) * 8U);
      bytes[static_cast<std::size_t>(bit / 8U)] ^= static_cast<std::uint8_t>(1U << (bit % 8U));
      ++st.corrupted;
    }
    std::uint64_t due = static_cast<std::uint64_t>(clock_.now_ms()) + cfg.delay_ms;
    if (roll(cfg.reorder_ppm)) {
      due += (1U + rng_.below(3)) * cfg.delay_ms;
      ++st.reordered;
    }
    queue_.push_back(Packet{due, next_order_++, dir, bytes});
    if (roll(cfg.duplicate_ppm)) {
      const std::uint64_t extra = (1U + rng_.below(3)) * cfg.delay_ms;
      queue_.push_back(Packet{due + extra, next_order_++, dir, std::move(bytes)});
      ++st.duplicated;
    }
  }

  SplitMix64 rng_;
  const bsn::Clock& clock_;
  FaultConfig cfg_[2];
  LinkStats stats_[2];
  std::vector<Packet> queue_;
  std::uint64_t next_order_ = 0;
  Side side_a_;
  Side side_b_;
};

}  // namespace bsn_test
