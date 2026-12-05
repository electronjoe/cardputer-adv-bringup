// Acoustic sonar: the speaker plays a short chirp every 50 ms, the mic records
// the echoes, and a matched filter turns each 50 ms frame into an echo profile
// against distance (the channel impulse response, "CIR").
//
// Speaker and mic share one clock through hal::AudioDuplex, so the received signal
// repeats every frame, exactly in step with the chirps. The matched filter
// therefore treats a frame as one period of a loop. It finds the strongest
// arrival, the direct speaker-to-mic path, and measures every echo from
// there. The unknown DMA/codec latency drops out, and a slipped sample is
// found again.
//
// The CIR is kept as signed values, not an envelope: at 16-19.5 kHz a few
// millimetres of movement flips an echo's phase, so MotionDetector sees tiny
// movements that barely change the envelope.
//
// Portable and deterministic: sin comes from sin_turns() (plain arithmetic),
// so the simulator gives the same pixels on every platform.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace sonar {

constexpr uint32_t kSampleRateHz = 48000;
constexpr int kFrame = 2400;             // 50 ms between chirps (20 pings/s)
constexpr int kChirpLen = 480;           // 10 ms chirp
constexpr int kRangeBins = 700;          // CIR kept: 0 .. ~2.5 m
constexpr int kGateStart = 70;           // ignore < ~25 cm: the direct path and the case ring there
constexpr float kSpeedOfSound = 343.0f;  // m/s, about 20 C
// Echo distance per CIR bin: one sample of round trip.
constexpr float kMetersPerBin = kSpeedOfSound / (2.0f * kSampleRateHz);  // ~3.6 mm
// Bins are counted from the direct path, which itself travels about this far
// (speaker to mic). An echo at bin k is (k * kMetersPerBin + kDirectPathM / 2) away.
constexpr float kDirectPathM = 0.025f;

// Distance of an echo at CIR bin k, in metres.
constexpr float bin_to_m(float k) { return k * kMetersPerBin + kDirectPathM / 2.0f; }

struct Band {
  float f0_hz;
  float f1_hz;
  const char* name;
};
// 16-19.5 kHz is quieter to people, 11-16 kHz is stronger on a small speaker.
constexpr std::array<Band, 2> kBands = {
    {{16000.0f, 19500.0f, "16-19.5k"}, {11000.0f, 16000.0f, "11-16k"}}};

// sin(2 * pi * turns), within 1e-9, using only + - * /.
double sin_turns(double turns);

// The windowed chirp at time t seconds after it starts (0 outside the chirp),
// peak 1. Continuous in t, so the simulator can delay it by part of a sample.
double chirp_at(double t, const Band& band);

class Sonar {
 public:
  Sonar();

  void set_band(int index);  // also drops the lock
  int band() const { return band_; }

  // One frame to play: the chirp at `amplitude` (0..1 of full scale), then silence.
  void fill_tx(float amplitude, int16_t* out) const;

  // Process one received frame (kFrame samples).
  void process(const int16_t* rx);

  // Forget the direct-path position; the next frame searches the whole frame.
  void unlock() { locked_ = false; }

  bool locked() const { return locked_; }
  // Where the direct path starts in the received frame.
  int lag() const { return lag_; }
  // The CIR: kRangeBins values, bin 0 = the direct path.
  const float* cir() const { return cir_.data(); }
  // Largest |sample| in the last raw frame (32767 = clipping).
  int rx_peak() const { return rx_peak_; }

 private:
  float correlate(int lag) const;

  int band_ = 0;
  std::array<float, kChirpLen> chirp_{};
  // High-pass biquad (Butterworth) state and coefficients.
  float b0_ = 0, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
  float x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
  // Filtered frame plus a copy of its start, so a correlation can run past
  // the end of the frame without wrapping its index.
  std::array<float, kFrame + kRangeBins + kChirpLen + 32> rx_{};
  std::array<float, kRangeBins> cir_{};
  bool locked_ = false;
  int lag_ = 0;
  float direct_ = 0.0f;  // smoothed |CIR[0]|
  int rx_peak_ = 0;
};

// Mean of the last kCount CIRs. The room is still from one ping to the next,
// so averaging keeps the echoes and cuts random noise (4 pings: half the
// noise amplitude, ~6 dB), at the cost of kCount pings of delay.
class CirAverager {
 public:
  static constexpr int kCount = 4;

  void reset();
  void add(const float* cir);
  // True once kCount CIRs have been added since reset().
  bool full() const { return added_ >= kCount; }
  const float* mean() const { return mean_.data(); }

 private:
  std::array<std::array<float, kRangeBins>, kCount> ring_{};
  std::array<float, kRangeBins> mean_{};
  int added_ = 0;
};

// Change detection on the CIR. It first calibrates on still frames: a
// baseline (the mean CIR), then how much each bin wobbles in a still room.
// After that, the gate (kGateStart onwards) is scored in windows of
// kWindowBins (~6 cm): each window's residual energy (CIR minus baseline)
// over its still-room energy. The worst window is divided by its typical
// still-room value (a third calibration phase), so score() is about 1 when
// nothing moves. (One sum over the whole gate would dilute a hand, which
// changes a few dozen of its ~630 bins, into the noise of the rest.)
// The baseline keeps adapting by `alpha` each frame while the score stays
// under `freeze_above`, so very slow drift is absorbed.
class MotionDetector {
 public:
  // Each calibration phase (baseline, bin noise, still score) is this long.
  static constexpr int kCalibrationFrames = 10;
  static constexpr int kWindowBins = 16;

  explicit MotionDetector(float alpha = 0.05f, float freeze_above = 1e30f);

  void reset();
  void set_freeze_above(float score) { freeze_above_ = score; }
  void update(const float* cir);

  bool calibrated() const { return frames_ >= 3 * kCalibrationFrames; }
  float score() const { return score_; }
  // The bin whose residual changed most in the last frame, and its distance.
  int strongest_bin() const { return strongest_bin_; }
  float strongest_m() const { return bin_to_m(static_cast<float>(strongest_bin_)); }
  // The loudest changed bin in the nearest window scoring above `above`, or
  // -1 if none does. The nearest change is where the mover is: what it also
  // disturbs further out (shadowed walls, bounces off it) arrives later.
  int nearest_bin(float above) const;
  static constexpr float kNearFraction = 0.01f;  // -20 dB
  const float* baseline() const { return baseline_.data(); }
  // Mean squared residual of each bin in the still room (from calibration):
  // how much that bin wobbles on its own, without any movement.
  const float* noise() const { return noise_.data(); }

 private:
  float alpha_;
  float freeze_above_;
  int frames_ = 0;
  std::array<float, kRangeBins> baseline_{};
  std::array<float, kRangeBins> noise_{};
  double still_score_ = 0.0;
  static constexpr int kWindows = (kRangeBins - kGateStart - kWindowBins) / (kWindowBins / 2) + 1;
  std::array<float, kWindows> window_score_{};  // last frame, before / still_score_
  std::array<int, kWindows> window_bin_{};
  float score_ = 0.0f;
  int strongest_bin_ = 0;
};

}  // namespace sonar
