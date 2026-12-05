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
