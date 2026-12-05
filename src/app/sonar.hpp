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
  // Mean squared change of each bin from one CIR to the next in the still
  // room (also from calibration).
  const float* ping_noise() const { return ping_noise_.data(); }
  // The last CIR given to update(), against the baseline ("what differs from
  // the still room") and against the CIR before it ("what changed since the
  // last ping": only what is moving right now).
  float residual(int k) const {
    return last_[static_cast<std::size_t>(k)] - baseline_[static_cast<std::size_t>(k)];
  }
  float ping_change(int k) const {
    return last_[static_cast<std::size_t>(k)] - prev_[static_cast<std::size_t>(k)];
  }

 private:
  float alpha_;
  float freeze_above_;
  int frames_ = 0;
  std::array<float, kRangeBins> baseline_{};
  std::array<float, kRangeBins> noise_{};
  std::array<float, kRangeBins> ping_noise_{};
  std::array<float, kRangeBins> last_{};
  std::array<float, kRangeBins> prev_{};
  double still_score_ = 0.0;
  static constexpr int kWindows = (kRangeBins - kGateStart - kWindowBins) / (kWindowBins / 2) + 1;
  std::array<float, kWindows> window_score_{};  // last frame, before / still_score_
  std::array<int, kWindows> window_bin_{};
  float score_ = 0.0f;
  int strongest_bin_ = 0;

  void score_and_adapt(const float* cir);
};

// What a waterfall row measures (see change_row).
enum class ChangeKind {
  kRoom,  // the last CIR against the learned still room
  kPing,  // the last CIR against the one before it
};

// Change levels: 0 is a change power under kChangeFloor times the bin's
// still-room noise (10 dB), then one level per doubling (3 dB), up to
// kChangeLevels - 1 (37 dB and more). Doublings, not log10, so every
// platform rounds alike and the simulator's pixels stay byte-exact.
constexpr float kChangeFloor = 10.0f;
constexpr int kChangeLevels = 11;

// One waterfall row: `cols` columns, each an equal slice of the CIR's bins,
// holding the level of the biggest change in that slice (power over that
// bin's still-room noise). All 0 until `m` has calibrated.
void change_row(const MotionDetector& m, ChangeKind kind, int cols, uint8_t* out);

// A scrolling history of change rows: distance across (columns), one row
// per ping, newest first. A hand moving towards the device draws a slanted
// line; something that moved and stopped draws a vertical
// one in the kRoom view and nothing in the kPing view.
class Waterfall {
 public:
  static constexpr int kCols = 224;  // one per pixel of the sonar plot
  static constexpr int kRows = 72;   // 3.6 s of pings

  void clear() { count_ = 0; }
  void push(const uint8_t* row);
  int rows() const { return count_; }
  // The row pushed `age` pings ago (0 = newest); age < rows().
  const uint8_t* row(int age) const {
    return rows_[static_cast<std::size_t>((head_ - 1 - age + 2 * kRows) % kRows)].data();
  }

 private:
  std::array<std::array<uint8_t, kCols>, kRows> rows_{};
  int head_ = 0;  // where the next row goes
  int count_ = 0;
};

}  // namespace sonar
