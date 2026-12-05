// A simulated room for hal::AudioDuplex. What the speaker plays comes back
// through a few echo paths, each with its own gain and delay: the direct
// speaker-to-mic path, a desk, a wall, and a "person" whose distance the
// scenario script can change. Delays are fractional (windowed-sinc
// interpolation), so a millimetre of movement shifts an echo's phase the way
// it does in a real room. There is also a fixed buffer latency, and a little
// deterministic noise. Levels follow the first hardware run: the direct path
// returns ~0.7% of what is played (at 0 dB mic gain), and the noise enters
// before the mic gain.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "app/sonar.hpp"
#include "hal/hal.hpp"

namespace sim {

class FakeDuplex : public hal::AudioDuplex {
 public:
  static constexpr int kLatency = 1000;  // samples of DMA + codec delay
  static constexpr int kTaps = 16;       // interpolation filter length
  static constexpr int kHistory = 4800;  // two frames of played audio

  FakeDuplex() {
    add_path(0.025, 0.0066, false);  // direct: 2.5 cm, one way
    add_path(0.40, 0.0010);          // desk edge
    add_path(2.60, 0.0006);          // wall, just past the range shown
    add_path(1.50, kPersonGain);     // the person (set_person_mm moves them)
  }

  bool start() override {
    running = true;
    return ok;
  }
  void stop() override { running = false; }
  void set_mic_gain(int step) override { gain_step = step; }

  bool set_tx_loop(const int16_t* samples, std::size_t count) override {
    loop_.assign(samples, samples + count);
    loop_pos_ = 0;
    return true;
  }

  // Each call is one frame of time: the simulated codec has just finished it.
  bool read_frame(int16_t* rx, std::size_t count) override {
    if (!running) return false;
    for (std::size_t i = 0; i < count; ++i) {
      history_[pos_ % kHistory] = loop_.empty() ? int16_t{0} : loop_[loop_pos_];
      if (!loop_.empty()) loop_pos_ = (loop_pos_ + 1) % loop_.size();
      double v = 0.0;
      for (const Path& p : paths_) {
        if (p.gain == 0.0) continue;
        // Sample delayed by p.whole + p.frac: taps around it.
        for (int j = 0; j < kTaps; ++j) {
          const long src = pos_ - slip_ - p.whole - (j - kTaps / 2 + 1);
          if (src < 0) continue;
          v += p.gain * p.taps[static_cast<std::size_t>(j)] *
               history_[static_cast<std::size_t>(src % kHistory)];
        }
      }
      v += noise();
      // Mic gain in 3 dB steps (x sqrt(2) per step, near enough).
      for (int s = 0; s < gain_step; ++s) v *= 1.4125375446227544;
      if (v > 32767.0) v = 32767.0;
      if (v < -32768.0) v = -32768.0;
      rx[i] = static_cast<int16_t>(v < 0 ? v - 0.5 : v + 0.5);
      ++pos_;
    }
    return ok;
  }

  // Distance of the "person" in millimetres (0 removes them).
  void set_person_mm(int mm) {
    static_assert(kPerson == 3, "the person is the fourth path added");
    if (mm <= 0) {
      paths_[kPerson].gain = 0.0;
      return;
    }
    set_path(paths_[kPerson], mm / 1000.0, kPersonGain, true);
  }

  // The recording falls `samples` behind the playback, as when a real device
  // drops input after falling behind: echoes arrive that much later in a frame.
  void slip(int samples) { slip_ += samples; }

  bool running = false;
  bool ok = true;
  int gain_step = 0;
  double noise_lsb = 0.2;  // before the mic gain

 private:
  static constexpr std::size_t kPerson = 3;
  static constexpr double kPersonGain = 0.0004;

  struct Path {
    double gain = 0.0;
    long whole = 0;
    std::array<double, kTaps> taps{};
  };

  void add_path(double meters, double gain, bool round_trip = true) {
    paths_.push_back({});
    set_path(paths_.back(), meters, gain, round_trip);
  }

  static void set_path(Path& p, double meters, double gain, bool round_trip) {
    const double samples =
        (round_trip ? 2.0 : 1.0) * meters / sonar::kSpeedOfSound * sonar::kSampleRateHz + kLatency;
    p.gain = gain;
    p.whole = static_cast<long>(samples);
    const double frac = samples - static_cast<double>(p.whole);
    // Hann-windowed sinc, centred on the fractional delay.
    for (int j = 0; j < kTaps; ++j) {
      const double x = (j - kTaps / 2 + 1) - frac;  // tap offset from the true delay
      const double sinc = x == 0.0 ? 1.0 : sonar::sin_turns(x / 2.0) / (3.141592653589793 * x);
      const double w = 0.5 + 0.5 * sonar::sin_turns(x / kTaps + 0.25);  // Hann: 0.5 + 0.5 cos
      p.taps[static_cast<std::size_t>(j)] = sinc * w;
    }
  }

  double noise() {
    seed_ = seed_ * 1103515245u + 12345u;  // fixed LCG: the same noise everywhere
    const int r = static_cast<int>((seed_ >> 16) % 2001u) - 1000;
    return noise_lsb * r / 1000.0;
  }

  std::vector<Path> paths_;
  std::array<int16_t, kHistory> history_{};
  long pos_ = 0;
  long slip_ = 0;
  std::vector<int16_t> loop_;
  std::size_t loop_pos_ = 0;
  uint32_t seed_ = 1;
};

}  // namespace sim
