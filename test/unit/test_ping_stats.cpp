#include <cmath>

#include "app/ping_stats.hpp"
#include "check.hpp"

TEST(empty_ping_stats_have_safe_defaults) {
  ping_stats::PingStats s;
  CHECK(!s.has_sample());
  CHECK_EQ(s.sent(), 0u);
  CHECK_EQ(s.received(), 0u);
  CHECK_EQ(s.lost(), 0u);
  CHECK_EQ(s.min_rtt_ms(), 0u);
  CHECK_EQ(s.max_rtt_ms(), 0u);
  CHECK_EQ(s.history_count(), std::size_t{0});
  CHECK_EQ(s.scale_ms(), 50u);
  CHECK(s.loss_pct() == 0.0f);
  CHECK(s.avg_rtt_ms() == 0.0f);
  CHECK(s.jitter_ms() == 0.0f);
}

TEST(replies_compute_min_avg_max_and_jitter) {
  ping_stats::PingStats s;
  s.record({1, true, 20, 116});
  s.record({2, true, 30, 116});
  s.record({3, true, 25, 117});

  CHECK(s.has_sample());
  CHECK(s.last_ok());
  CHECK_EQ(s.sent(), 3u);
  CHECK_EQ(s.received(), 3u);
  CHECK_EQ(s.lost(), 0u);
  CHECK_EQ(s.min_rtt_ms(), 20u);
  CHECK_EQ(s.max_rtt_ms(), 30u);
  CHECK_EQ(s.last_rtt_ms(), 25u);
  CHECK_EQ(s.last_ttl(), uint8_t{117});
  CHECK_EQ(s.last_seq(), uint16_t{3});
  CHECK(std::fabs(s.avg_rtt_ms() - 25.0f) < 0.001f);
  // Consecutive diffs: |30 - 20| = 10, |25 - 30| = 5 -> avg 7.5 ms.
  CHECK(std::fabs(s.jitter_ms() - 7.5f) < 0.001f);
  CHECK(s.loss_pct() == 0.0f);
  CHECK_EQ(s.scale_ms(), 50u);
}

TEST(timeouts_update_loss_without_corrupting_rtt) {
  ping_stats::PingStats s;
  s.record({1, true, 40, 57});
  s.record({2, false, 0, 0});
  s.record({3, true, 60, 57});
  s.record({4, false, 0, 0});

  CHECK_EQ(s.sent(), 4u);
  CHECK_EQ(s.received(), 2u);
  CHECK_EQ(s.lost(), 2u);
  CHECK(!s.last_ok());
  CHECK_EQ(s.last_seq(), uint16_t{4});
  CHECK_EQ(s.min_rtt_ms(), 40u);
  CHECK_EQ(s.max_rtt_ms(), 60u);
  CHECK(std::fabs(s.avg_rtt_ms() - 50.0f) < 0.001f);
  CHECK(std::fabs(s.jitter_ms() - 20.0f) < 0.001f);
  CHECK(std::fabs(s.loss_pct() - 50.0f) < 0.001f);
  CHECK_EQ(s.scale_ms(), 100u);
}

TEST(history_wraps_and_auto_scales_to_visible_window) {
  ping_stats::PingStats s;
  s.record({1, true, 450, 116});
  CHECK_EQ(s.scale_ms(), 500u);

  // Push kHistory more low-RTT pings so the 450 ms spike scrolls off the chart.
  for (std::size_t i = 0; i < ping_stats::kHistory; ++i) {
    s.record({static_cast<uint16_t>(i + 2), true, 18, 116});
  }
  CHECK_EQ(s.history_count(), ping_stats::kHistory);
  CHECK_EQ(s.history(0).rtt_ms, uint16_t{18});
  CHECK_EQ(s.history(ping_stats::kHistory - 1).rtt_ms, uint16_t{18});
  CHECK_EQ(s.scale_ms(), 25u);
  // Session-wide max still remembers the spike.
  CHECK_EQ(s.max_rtt_ms(), 450u);

  s.reset();
  CHECK_EQ(s.sent(), 0u);
  CHECK_EQ(s.history_count(), std::size_t{0});
}
