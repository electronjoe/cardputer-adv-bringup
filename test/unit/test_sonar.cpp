#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "app/sonar.hpp"
#include "check.hpp"
#include "sim/fake_duplex.hpp"

using namespace sonar;

namespace {

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// Distance of the loudest echo envelope between bins lo and hi: the carrier
// swings sign every few bins, so smooth |CIR| over 5 bins first.
float echo_m(const Sonar& s, int lo, int hi) {
  int best = lo;
  float best_e = -1.0f;
  for (int k = lo; k < hi; ++k) {
    float e = 0.0f;
    for (int j = -2; j <= 2; ++j) e += std::fabs(s.cir()[k + j]);
    if (e > best_e) best_e = e, best = k;
  }
  return bin_to_m(static_cast<float>(best));
}

// Run the simulated room for `frames` pings.
void run(sim::FakeDuplex& room, Sonar& s, MotionDetector* m, int frames, float volume = 0.5f) {
  room.start();
  room.set_mic_gain(8);
  std::vector<int16_t> tx(kFrame), rx(kFrame);
  s.fill_tx(volume, tx.data());
  room.set_tx_loop(tx.data(), tx.size());
  for (int i = 0; i < frames; ++i) {
    room.read_frame(rx.data(), rx.size());
    s.process(rx.data());
    if (m) m->update(s.cir());
  }
}

}  // namespace

TEST(sin_turns_matches_sin) {
  for (double t = -3.0; t <= 3.0; t += 0.0137) {
    CHECK(near(sin_turns(t), std::sin(2.0 * M_PI * t), 1e-9));
  }
}

TEST(chirp_is_windowed_and_full_scale) {
  const Band& b = kBands[0];
  CHECK_EQ(chirp_at(-0.001, b), 0.0);
  CHECK_EQ(chirp_at(0.0, b), 0.0);  // window starts at zero
  CHECK_EQ(chirp_at(0.010, b), 0.0);
  double peak = 0.0;
  for (int n = 0; n < kChirpLen; ++n) peak = std::fmax(peak, std::fabs(chirp_at(n / 48000.0, b)));
  CHECK(peak > 0.99 && peak <= 1.0);
}

TEST(tx_frame_is_chirp_then_silence) {
  Sonar s;
  std::vector<int16_t> tx(kFrame);
  s.fill_tx(0.5f, tx.data());
  int peak = 0;
  for (int n = 0; n < kChirpLen; ++n) peak = std::max(peak, std::abs(int{tx[n]}));
  CHECK(peak > 16000 && peak <= 16384);
  for (int n = kChirpLen; n < kFrame; ++n) CHECK_EQ(tx[n], 0);
}

TEST(locks_onto_the_direct_path_despite_latency) {
  sim::FakeDuplex room;
  Sonar s;
  run(room, s, nullptr, 3);
  CHECK(s.locked());
  // 1000 samples of latency plus 2.5 cm of air (3.5 samples), plus a couple
  // of samples of filter delay; it locks onto the carrier peak nearest that.
  CHECK(std::abs(s.lag() - (sim::FakeDuplex::kLatency + 4)) <= 3);
}

TEST(finds_the_person_at_the_right_distance) {
  for (int band = 0; band < 2; ++band) {
    sim::FakeDuplex room;
    room.set_person_mm(1500);
    Sonar s;
    s.set_band(band);
    run(room, s, nullptr, 3);
    // The desk at 0.40 m is louder than the person, so look beyond it.
    CHECK(near(echo_m(s, 200, kRangeBins - 2), 1.5, 0.02));
    CHECK(near(echo_m(s, kGateStart, 200), 0.40, 0.02));
  }
}

TEST(a_still_room_scores_about_one) {
  sim::FakeDuplex room;
  Sonar s;
  MotionDetector m;
  run(room, s, &m, 3 * MotionDetector::kCalibrationFrames);
  CHECK(m.calibrated());
  float sum = 0.0f, worst = 0.0f;
  for (int i = 0; i < 100; ++i) {
    run(room, s, &m, 1);
    sum += m.score();
    worst = std::fmax(worst, m.score());
  }
  CHECK(sum / 100 < 1.5f);  // about 1 on average
  CHECK(worst < 5.0f);      // and no single frame near an alarm
}

TEST(a_3mm_twitch_scores_high_at_its_distance) {
  sim::FakeDuplex room;
  Sonar s;
  MotionDetector m;
  run(room, s, &m, 3 * MotionDetector::kCalibrationFrames);
  room.set_person_mm(1503);
  run(room, s, &m, 2);
  CHECK(m.score() > 20.0f);
  CHECK(near(m.strongest_m(), 1.5, 0.05));
  CHECK(near(bin_to_m(static_cast<float>(m.nearest_bin(3.0f))), 1.5, 0.08));
}

TEST(slow_drift_is_absorbed) {
  sim::FakeDuplex room;
  Sonar s;
  MotionDetector m{0.2f};
  run(room, s, &m, 3 * MotionDetector::kCalibrationFrames);
  float worst = 0.0f;
  for (int i = 1; i <= 40; ++i) {  // 0.02 mm per ping
    room.set_person_mm(1500);      // whole mm only: stand still, it's the baseline that adapts
    run(room, s, &m, 1);
    worst = std::fmax(worst, m.score());
  }
  CHECK(worst < 5.0f);
}

TEST(follows_a_slip_of_a_few_samples) {
  sim::FakeDuplex room;
  Sonar s;
  run(room, s, nullptr, 3);
  const int lag = s.lag();
  room.slip(5);
  run(room, s, nullptr, 3);
  CHECK(s.locked());
  CHECK_EQ((s.lag() - lag + kFrame) % kFrame, 5);
}

namespace {

// A room with a torso at 1 m and a hand that the test moves, pinged at the
// app's defaults. Detector as on the sonar screen: fed every ping's CIR.
struct Body {
  sim::FakeDuplex room;
  Sonar s;
  MotionDetector m{0.05f, 3.0f};
  int hand = -1;
  std::vector<int16_t> tx = std::vector<int16_t>(kFrame), rx = std::vector<int16_t>(kFrame);

  Body(double rt60_s, int hand_mm) {
    room.set_person_mm(0);
    room.add_scatterer(1000, 0.0006);  // torso
    hand = room.add_scatterer(hand_mm, 0.0002);
    room.set_reverb(rt60_s);
    room.start();
    room.set_mic_gain(8);
    s.set_band(1);
    s.fill_tx(0.8f, tx.data());
    room.set_tx_loop(tx.data(), tx.size());
    for (int i = 0; i < 20; ++i)
      ping(false);  // the room's ringing builds up, as in the app's warm-up
    for (int i = 0; i < 3 * MotionDetector::kCalibrationFrames; ++i) ping();
  }
  void ping(bool detect = true) {
    room.read_frame(rx.data(), rx.size());
    s.process(rx.data());
    if (detect) m.update(s.cir());
  }
};

int m_to_bin(double m) { return static_cast<int>((m - kDirectPathM / 2) / kMetersPerBin); }

// Waves the hand around hand_mm for `pings`; returns the nearest distance
// the detector reported and, over the bins from the gate to 7 cm short of
// the hand, the median of each bin's worst room change (power over noise).
struct Wave {
  float nearest_m = 99.0f;
  float nearer = 0.0f;
};
Wave wave_hand(Body& b, int hand_mm, int pings) {
  Wave w;
  const int lo = kGateStart, hi = m_to_bin(hand_mm / 1000.0) - 20;
  std::vector<float> worst(static_cast<std::size_t>(hi - lo), 0.0f);
  for (int i = 0; i < pings; ++i) {
    b.room.move_scatterer(b.hand, hand_mm + static_cast<int>(15.0 * std::sin(i * 1.3)));
    b.ping();
    const int nb = b.m.nearest_bin(3.0f);
    if (nb >= 0) w.nearest_m = std::fmin(w.nearest_m, bin_to_m(static_cast<float>(nb)));
    for (int k = lo; k < hi; ++k) {
      float& x = worst[static_cast<std::size_t>(k - lo)];
      x = std::fmax(x, b.m.residual(k) * b.m.residual(k) / b.m.noise()[k]);
    }
  }
  std::sort(worst.begin(), worst.end());
  w.nearer = worst[worst.size() / 2];
  return w;
}

}  // namespace

TEST(ping_change_shows_only_what_is_moving_now) {
  sim::FakeDuplex room;
  Sonar s;
  MotionDetector m;
  run(room, s, &m, 3 * MotionDetector::kCalibrationFrames);
  const int k = m_to_bin(1.52);
  room.set_person_mm(1520);  // the person steps 2 cm...
  run(room, s, &m, 1);
  float moved = 0.0f;
  for (int j = k - 10; j <= k + 10; ++j)
    moved = std::fmax(moved, m.ping_change(j) * m.ping_change(j) / m.ping_noise()[j]);
  CHECK(moved > 100.0f);
  run(room, s, &m,
      2);  // ...and stands still: still different from the room, not from the last ping
  float room_change = 0.0f, ping_change = 0.0f;
  for (int j = k - 10; j <= k + 10; ++j) {
    room_change = std::fmax(room_change, m.residual(j) * m.residual(j) / m.noise()[j]);
    ping_change = std::fmax(ping_change, m.ping_change(j) * m.ping_change(j) / m.ping_noise()[j]);
  }
  CHECK(room_change > 100.0f);
  CHECK(ping_change < 20.0f);
}

TEST(a_frozen_baseline_does_not_learn_a_waving_hand) {
  // The sonar screen's detector stops adapting while the score is high, so
  // after the hand goes back where it was the room reads still again. (One
  // that kept adapting would have soaked up a smear of the hand's positions.)
  for (const bool freeze : {true, false}) {
    sim::FakeDuplex room;
    Sonar s;
    MotionDetector m{0.05f, freeze ? 3.0f : 1e30f};
    run(room, s, &m, 3 * MotionDetector::kCalibrationFrames);
    for (int i = 0; i < 40; ++i) {
      room.set_person_mm(1500 + static_cast<int>(20.0 * std::sin(i * 0.9)));
      run(room, s, &m, 1);
    }
    room.set_person_mm(1500);
    run(room, s, &m, 3);
    if (freeze) {
      CHECK(m.score() < 5.0f);
    } else {
      CHECK(m.score() > 20.0f);
    }
  }
}

TEST(a_still_reverberant_room_locks_and_scores_about_one) {
  Body b(0.35, 600);
  CHECK(b.s.locked());
  float worst = 0.0f;
  for (int i = 0; i < 60; ++i) {
    b.ping();
    worst = std::fmax(worst, b.m.score());
  }
  CHECK(worst < 5.0f);
}

// Documents the limitation the hardware showed (docs/SONAR.md): with a ping
// every 50 ms, a room that rings for longer carries a hand's change to every
// distance in the following frames, nearer than the hand included, and
// "nearest change" stops meaning "where the mover is". In a room without
// reverb it does. When the pings change (longer period or coded chirps),
// this test should be turned round.
TEST(reverb_from_earlier_pings_puts_change_nearer_than_the_hand) {
  Body dry(0.0, 600);
  const Wave d = wave_hand(dry, 600, 20);
  CHECK(d.nearest_m > 0.48f && d.nearest_m < 0.62f);

  Body wet(0.35, 600);
  const Wave w = wave_hand(wet, 600, 20);
  CHECK(w.nearest_m < 0.40f);         // the marker jumps well short of the hand
  CHECK(w.nearer > 4.0f * d.nearer);  // typically ~9 dB more change nearer than the hand
}

TEST(change_row_levels_double_per_step) {
  sim::FakeDuplex room;
  Sonar s;
  MotionDetector m;
  std::array<uint8_t, Waterfall::kCols> row{};
  change_row(m, ChangeKind::kRoom, Waterfall::kCols, row.data());
  for (uint8_t v : row) CHECK_EQ(int{v}, 0);  // nothing before calibration
  run(room, s, &m, 3 * MotionDetector::kCalibrationFrames);
  room.set_person_mm(1520);
  run(room, s, &m, 1);
  change_row(m, ChangeKind::kRoom, Waterfall::kCols, row.data());
  const int col = m_to_bin(1.52) * Waterfall::kCols / kRangeBins;
  int at = 0;
  for (int x = col - 1; x <= col + 1; ++x) at = std::max(at, int{row[static_cast<std::size_t>(x)]});
  CHECK_EQ(at, kChangeLevels - 1);  // a 2 cm step is far above the noise
  int quiet = 0;                    // most of the plot stays dark
  for (uint8_t v : row) quiet += v == 0;
  CHECK(quiet > Waterfall::kCols / 2);
}

TEST(waterfall_keeps_the_newest_rows_first) {
  Waterfall w;
  std::array<uint8_t, Waterfall::kCols> row{};
  for (int i = 0; i < Waterfall::kRows + 5; ++i) {
    row[0] = static_cast<uint8_t>(i % 256);
    w.push(row.data());
  }
  CHECK_EQ(w.rows(), Waterfall::kRows);
  CHECK_EQ(int{w.row(0)[0]}, Waterfall::kRows + 4);
  CHECK_EQ(int{w.row(Waterfall::kRows - 1)[0]}, 5);
  w.clear();
  CHECK_EQ(w.rows(), 0);
}
