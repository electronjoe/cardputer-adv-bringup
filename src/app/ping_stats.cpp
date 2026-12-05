#include "ping_stats.hpp"

namespace ping_stats {

void PingStats::reset() { *this = PingStats{}; }

void PingStats::record(const hal::PingSample& sample) {
  ++sent_;
  last_ok_ = sample.ok;
  last_seq_ = sample.seq;
  if (sample.ok) {
    last_rtt_ms_ = sample.rtt_ms;
    last_ttl_ = sample.ttl;
    if (received_ == 0) {
      min_rtt_ms_ = sample.rtt_ms;
      max_rtt_ms_ = sample.rtt_ms;
    } else {
      if (sample.rtt_ms < min_rtt_ms_) min_rtt_ms_ = sample.rtt_ms;
      if (sample.rtt_ms > max_rtt_ms_) max_rtt_ms_ = sample.rtt_ms;
    }
    sum_rtt_ms_ += sample.rtt_ms;
    ++received_;

    if (has_prev_ok_) {
      const uint32_t diff = sample.rtt_ms >= prev_rtt_ms_ ? sample.rtt_ms - prev_rtt_ms_
                                                          : prev_rtt_ms_ - sample.rtt_ms;
      jitter_sum_ms_ += diff;
      ++jitter_count_;
    }
    has_prev_ok_ = true;
    prev_rtt_ms_ = sample.rtt_ms;
  }

  const uint16_t clamped = sample.rtt_ms > 65535u ? 65535u : static_cast<uint16_t>(sample.rtt_ms);
  hist_[hist_head_] = {sample.ok, sample.ok ? clamped : uint16_t{0}};
  hist_head_ = (hist_head_ + 1) % kHistory;
  if (hist_count_ < kHistory) ++hist_count_;
}

float PingStats::loss_pct() const {
  if (sent_ == 0) return 0.0f;
  return 100.0f * static_cast<float>(lost()) / static_cast<float>(sent_);
}

float PingStats::avg_rtt_ms() const {
  if (received_ == 0) return 0.0f;
  return static_cast<float>(sum_rtt_ms_) / static_cast<float>(received_);
}

float PingStats::jitter_ms() const {
  if (jitter_count_ == 0) return 0.0f;
  return static_cast<float>(jitter_sum_ms_) / static_cast<float>(jitter_count_);
}

Entry PingStats::history(std::size_t index) const {
  if (index >= hist_count_) return {};
  const std::size_t oldest = hist_count_ < kHistory ? 0 : hist_head_;
  return hist_[(oldest + index) % kHistory];
}

uint32_t PingStats::scale_ms() const {
  uint32_t peak = 0;
  for (std::size_t i = 0; i < hist_count_; ++i) {
    const Entry e = history(i);
    if (e.ok && e.rtt_ms > peak) peak = e.rtt_ms;
  }
  if (peak == 0) return 50;
  static constexpr uint32_t kCeilings[] = {25, 50, 100, 200, 500, 1000, 2000, 5000};
  for (uint32_t c : kCeilings) {
    if (peak <= c) return c;
  }
  return peak;
}

}  // namespace ping_stats
