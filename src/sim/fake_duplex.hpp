// A simulated room for hal::AudioDuplex. What the speaker plays comes back
// through a few echo paths, each with its own gain and delay: the direct
// speaker-to-mic path, a desk, a wall, and a "person" whose distance the
// scenario script can change. Delays are fractional (windowed-sinc
// interpolation), so a millimetre of movement shifts an echo's phase the way
// it does in a real room. There is also a fixed buffer latency, and a little
// deterministic noise. Levels follow the first hardware run: the direct path
// returns ~0.7% of what is played (at 0 dB mic gain), and the noise enters
// before the mic gain.
//
// The default room is deliberately simple (the e2e goldens use it). Tests
// can make it more like a real one:
// - set_reverb(): the room keeps ringing after each chirp, a dense tail of
//   reflections that decays 60 dB over rt60 seconds, much longer than a
//   50 ms frame. Every path feeds it: the speaker, and every echo (each
//   scatterer re-radiates what hits it). So a moving hand also changes the
//   tail at every later delay, and with a ping every 50 ms "later" reaches
//   every distance in the next frames, nearer than the hand included.
// - add_scatterer() / move_scatterer(): extra moving points (a hand, an arm,
//   a torso), so one movement can change several distances at once.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "app/sonar.hpp"
#include "hal/hal.hpp"

namespace sim {

class FakeDuplex : public hal::AudioDuplex {
 public:
  static constexpr int kLatency = 1000;         // samples of DMA + codec delay
  static constexpr int kTaps = 16;              // interpolation filter length
  static constexpr int kHistory = 4800;         // two frames of played audio
  static constexpr int kReverbHistory = 32768;  // > the longest tail (0.68 s)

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
      double into_room = 0.0;  // what the paths send into the reverb
      for (const Path& p : paths_) {
        if (p.gain == 0.0) continue;
        // Sample delayed by p.whole + p.frac: taps around it.
        double e = 0.0;
        for (int j = 0; j < kTaps; ++j) {
          const long src = pos_ - slip_ - p.whole - (j - kTaps / 2 + 1);
          if (src < 0) continue;
          e += p.taps[static_cast<std::size_t>(j)] *
               history_[static_cast<std::size_t>(src % kHistory)];
        }
        v += p.gain * e;
        // A source's sound at the mic falls as 1/distance but the reverb it
        // excites doesn't: weight each path by how far its last leg is.
        into_room += p.gain * e * p.meters;
      }
      if (!tail_.empty()) {
        reverb_in_[static_cast<std::size_t>(pos_ % kReverbHistory)] = into_room;
        for (const Tap& t : tail_) {
          if (pos_ >= t.delay) {
            v += t.gain * reverb_in_[static_cast<std::size_t>((pos_ - t.delay) % kReverbHistory)];
          }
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

  // Make the room ring: a tail of `taps` reflections from 3 ms to rt60_s,
  // decaying 60 dB over rt60_s. `critical_m` sets its level: the distance
  // at which a source's reverb carries as much energy as its own direct
  // sound (typically 0.5-1.5 m in a furnished room). rt60_s = 0 turns it off.
  void set_reverb(double rt60_s, double critical_m = 0.5, int taps = 400) {
    tail_.clear();
    if (rt60_s <= 0.0) return;
    const long first = static_cast<long>(0.003 * sonar::kSampleRateHz);
    const long last = static_cast<long>(rt60_s * sonar::kSampleRateHz);
    // A source heard at amplitude A from r metres feeds A * r into the room,
    // so its tail energy is (A r)^2 * sum(gain^2). That equals A^2 at
    // r = critical_m when sum(gain^2) = 1 / critical_m^2; the decay's mean
    // square over the tail is about 1 / (2 * 6.91).
    const double per_tap = std::sqrt(2.0 * 6.907755 / taps) / critical_m;
    uint32_t seed = 12345u;
    auto next = [&seed] {
      seed = seed * 1103515245u + 12345u;
      return static_cast<double>((seed >> 8) & 0xFFFF) / 65536.0;  // [0, 1)
    };
    for (int i = 0; i < taps; ++i) {
      const long delay = first + static_cast<long>(next() * static_cast<double>(last - first));
      const double t = static_cast<double>(delay) / sonar::kSampleRateHz;
      const double sign = next() < 0.5 ? -1.0 : 1.0;
      tail_.push_back({delay, sign * per_tap * std::exp(-6.907755 * t / rt60_s)});
    }
    reverb_in_.assign(kReverbHistory, 0.0);
  }

  // Extra point echoes ("scatterers") at `mm` with amplitude `gain` (the
  // person is 0.0004, the desk 0.001). Returns an id for move_scatterer.
  int add_scatterer(int mm, double gain) {
    paths_.push_back({});
    set_path(paths_.back(), mm / 1000.0, gain, true);
    return static_cast<int>(paths_.size()) - 1;
  }
  void move_scatterer(int id, int mm) {
    Path& p = paths_[static_cast<std::size_t>(id)];
    set_path(p, mm / 1000.0, p.gain, true);
  }
  // Moves to a distance in micrometres: for smooth, slow movements.
  void move_scatterer_um(int id, long um) {
    Path& p = paths_[static_cast<std::size_t>(id)];
    set_path(p, static_cast<double>(um) / 1e6, p.gain, true);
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
    double meters = 0.0;  // one way
    long whole = 0;
    std::array<double, kTaps> taps{};
  };
  struct Tap {
    long delay;  // samples
    double gain;
  };

  void add_path(double meters, double gain, bool round_trip = true) {
    paths_.push_back({});
    set_path(paths_.back(), meters, gain, round_trip);
  }

  static void set_path(Path& p, double meters, double gain, bool round_trip) {
    const double samples =
        (round_trip ? 2.0 : 1.0) * meters / sonar::kSpeedOfSound * sonar::kSampleRateHz + kLatency;
    p.gain = gain;
    p.meters = meters;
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
  std::vector<Tap> tail_;
  std::vector<double> reverb_in_;
  std::array<int16_t, kHistory> history_{};
  long pos_ = 0;
  long slip_ = 0;
  std::vector<int16_t> loop_;
  std::size_t loop_pos_ = 0;
  uint32_t seed_ = 1;
};

}  // namespace sim
