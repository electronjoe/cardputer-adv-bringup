// Rolling ICMP ping statistics and recent RTT history.
// Portable: pure arithmetic over hal::PingSample, no I/O or platform headers.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hal/hal.hpp"

namespace ping_stats {

// 56 bars at 4 px pitch = 224 px wide (fits inside the 240 px screen with 8 px margins).
constexpr std::size_t kHistory = 56;

struct Entry {
  bool ok = false;
  uint16_t rtt_ms = 0;
};

class PingStats {
 public:
  void reset();
  void record(const hal::PingSample& sample);

  uint32_t sent() const { return sent_; }
  uint32_t received() const { return received_; }
  uint32_t lost() const { return sent_ - received_; }
  float loss_pct() const;

  bool has_sample() const { return sent_ > 0; }
  bool last_ok() const { return last_ok_; }
  uint32_t last_rtt_ms() const { return last_rtt_ms_; }
  uint8_t last_ttl() const { return last_ttl_; }
  uint16_t last_seq() const { return last_seq_; }

  uint32_t min_rtt_ms() const { return received_ > 0 ? min_rtt_ms_ : 0; }
  uint32_t max_rtt_ms() const { return received_ > 0 ? max_rtt_ms_ : 0; }
  float avg_rtt_ms() const;
  // Mean absolute difference between consecutive successful RTTs (ms).
  float jitter_ms() const;

  std::size_t history_count() const { return hist_count_; }
  // 0 = oldest visible entry, history_count() - 1 = newest.
  Entry history(std::size_t index) const;
  // Nice round ceiling (ms) for plotting the visible history.
  uint32_t scale_ms() const;

 private:
  uint32_t sent_ = 0;
  uint32_t received_ = 0;
  bool last_ok_ = false;
  uint32_t last_rtt_ms_ = 0;
  uint8_t last_ttl_ = 0;
  uint16_t last_seq_ = 0;

  uint32_t min_rtt_ms_ = 0;
  uint32_t max_rtt_ms_ = 0;
  uint64_t sum_rtt_ms_ = 0;

  bool has_prev_ok_ = false;
  uint32_t prev_rtt_ms_ = 0;
  uint64_t jitter_sum_ms_ = 0;
  uint32_t jitter_count_ = 0;

  std::array<Entry, kHistory> hist_{};
  std::size_t hist_head_ = 0;  // next slot to overwrite
  std::size_t hist_count_ = 0;
};

}  // namespace ping_stats
