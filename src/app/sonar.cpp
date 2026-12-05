#include "sonar.hpp"

#include <cmath>

namespace sonar {
namespace {

constexpr double kChirpSeconds = static_cast<double>(kChirpLen) / kSampleRateHz;
constexpr double kTukeyAlpha = 0.25;  // tapered fraction of the chirp
constexpr double kTwoPi = 6.283185307179586;
constexpr int kTrackWindow = 8;  // samples the direct path may slip per frame

}  // namespace

double sin_turns(double turns) {
  double f = turns - std::floor(turns);  // [0, 1); floor is exact
  double sign = 1.0;
  if (f >= 0.5) {
    f -= 0.5;
    sign = -1.0;
  }
  if (f > 0.25) f = 0.5 - f;  // [0, 0.25]: sin is symmetric about a quarter turn
  const double x = kTwoPi * f;
  const double x2 = x * x;
  // Taylor series to x^15: error below 1e-11 on [0, pi/2].
  double s = 1.0 / 1307674368000.0;
  s = 1.0 / 6227020800.0 - x2 * s;
  s = 1.0 / 39916800.0 - x2 * s;
  s = 1.0 / 362880.0 - x2 * s;
  s = 1.0 / 5040.0 - x2 * s;
  s = 1.0 / 120.0 - x2 * s;
  s = 1.0 / 6.0 - x2 * s;
  s = 1.0 - x2 * s;
  return sign * x * s;
}

double chirp_at(double t, const Band& band) {
  if (t < 0.0 || t >= kChirpSeconds) return 0.0;
  const double f0 = band.f0_hz, f1 = band.f1_hz;
  const double turns = f0 * t + (f1 - f0) / (2.0 * kChirpSeconds) * t * t;
  // Tukey window: raised-cosine ramps over the first and last 1.25 ms.
  const double ramp = kTukeyAlpha * kChirpSeconds / 2.0;
  double w = 1.0;
  const double edge = t < ramp ? t : (kChirpSeconds - t < ramp ? kChirpSeconds - t : -1.0);
  if (edge >= 0.0) w = 0.5 - 0.5 * sin_turns(edge / (2.0 * ramp) + 0.25);  // 0.5 - 0.5 cos
  return w * sin_turns(turns);
}

Sonar::Sonar() { set_band(0); }

void Sonar::set_band(int index) {
  band_ = index;
  const Band& band = kBands[static_cast<std::size_t>(index)];
  for (int n = 0; n < kChirpLen; ++n) {
    chirp_[static_cast<std::size_t>(n)] =
        static_cast<float>(chirp_at(static_cast<double>(n) / kSampleRateHz, band));
  }
  // The receive reference is the chirp tapered by a Hann window: its range
  // sidelobes (faint copies of each echo at nearby distances) drop from about
  // -20 to -28 dB, for ~1 dB less sensitivity. Normalised so CIR values are
  // echo amplitudes in sample units.
  double energy = 0.0;
  for (int n = 0; n < kChirpLen; ++n) {
    const double c = chirp_[static_cast<std::size_t>(n)];
    const double hann = 0.5 - 0.5 * sin_turns(static_cast<double>(n) / (kChirpLen - 1) + 0.25);
    chirp_[static_cast<std::size_t>(n)] = static_cast<float>(c * hann);
    energy += c * c * hann;
  }
  for (float& c : chirp_) c = static_cast<float>(c / energy);

  // Butterworth high-pass 3 kHz below the band: keeps voices and room noise
  // out of the matched filter.
  const double w0 = (band.f0_hz - 3000.0) / kSampleRateHz;  // in turns
  const double cosw = sin_turns(w0 + 0.25);
  const double alpha = sin_turns(w0) * 0.70710678118654752;  // sin(w0) / (2Q), Q = 1/sqrt(2)
  const double a0 = 1.0 + alpha;
  b0_ = static_cast<float>((1.0 + cosw) / 2.0 / a0);
  b1_ = static_cast<float>(-(1.0 + cosw) / a0);
  b2_ = b0_;
  a1_ = static_cast<float>(-2.0 * cosw / a0);
  a2_ = static_cast<float>((1.0 - alpha) / a0);
  x1_ = x2_ = y1_ = y2_ = 0.0f;
  locked_ = false;
}

void Sonar::fill_tx(float amplitude, int16_t* out) const {
  const Band& band = kBands[static_cast<std::size_t>(band_)];
  const double scale = 32767.0 * amplitude;
  for (int n = 0; n < kFrame; ++n) {
    const double v = scale * chirp_at(static_cast<double>(n) / kSampleRateHz, band);
    out[n] = static_cast<int16_t>(v < 0 ? v - 0.5 : v + 0.5);
  }
}

float Sonar::correlate(int lag) const {
  float sum = 0.0f;
  const float* x = rx_.data() + lag;
  for (int m = 0; m < kChirpLen; ++m) sum += x[m] * chirp_[static_cast<std::size_t>(m)];
  return sum;
}

void Sonar::process(const int16_t* rx) {
  int peak = 0;
  for (int i = 0; i < kFrame; ++i) {
    const int v = rx[i];
    const int a = v < 0 ? -v : v;
    if (a > peak) peak = a;
    const float x = static_cast<float>(v);
    const float y = b0_ * x + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
    x2_ = x1_, x1_ = x, y2_ = y1_, y1_ = y;
    rx_[static_cast<std::size_t>(i)] = y;
  }
  rx_peak_ = peak;
  for (std::size_t i = kFrame; i < rx_.size(); ++i) rx_[i] = rx_[i - kFrame];

  if (locked_) {
    // Follow the direct path within a few samples of where it was. Neighbouring
    // carrier peaks can be nearly equal, so only move to a clearly better one:
    // hopping between them would look like the whole room moving.
    const float here = std::fabs(correlate(lag_));
    int best = lag_;
    float best_abs = here;
    for (int d = -kTrackWindow; d <= kTrackWindow; ++d) {
      const int lag = (lag_ + d + kFrame) % kFrame;
      const float a = std::fabs(correlate(lag));
      if (a > best_abs) best_abs = a, best = lag;
    }
    if (best_abs < 0.3f * direct_) {
      locked_ = false;  // lost it: search the whole frame below
    } else {
      if (best_abs > 1.3f * here) lag_ = best;
      direct_ = 0.9f * direct_ + 0.1f * std::fabs(correlate(lag_));
    }
  }
  if (!locked_) {
    // The direct path is the loudest arrival, so its chirp contains the
    // loudest filtered sample: only lags up to one chirp before it can match.
    // (A fifth of the work of trying every lag, so a frame stays under 50 ms.)
    int loudest = 0;
    for (int i = 1; i < kFrame; ++i) {
      if (std::fabs(rx_[static_cast<std::size_t>(i)]) >
          std::fabs(rx_[static_cast<std::size_t>(loudest)]))
        loudest = i;
    }
    float best_abs = -1.0f;
    for (int d = -kChirpLen - kTrackWindow; d <= kTrackWindow; ++d) {
      const int lag = (loudest + d + 2 * kFrame) % kFrame;
      const float a = std::fabs(correlate(lag));
      if (a > best_abs) best_abs = a, lag_ = lag;
    }
    direct_ = best_abs;
    locked_ = best_abs > 0.0f;
  }
  for (int k = 0; k < kRangeBins; ++k) {
    cir_[static_cast<std::size_t>(k)] = correlate((lag_ + k) % kFrame);
  }
}

void CirAverager::reset() { added_ = 0; }

void CirAverager::add(const float* cir) {
  auto& slot = ring_[static_cast<std::size_t>(added_ % kCount)];
  for (int k = 0; k < kRangeBins; ++k) slot[static_cast<std::size_t>(k)] = cir[k];
  ++added_;
  if (added_ >= 2 * kCount) added_ -= kCount;  // stays "full", never overflows
  const int n = added_ < kCount ? added_ : kCount;
  for (int k = 0; k < kRangeBins; ++k) {
    float sum = 0.0f;
    for (int i = 0; i < n; ++i)
      sum += ring_[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)];
    mean_[static_cast<std::size_t>(k)] = sum / static_cast<float>(n);
  }
}

int MotionDetector::nearest_bin(float above) const {
  if (!calibrated()) return -1;
  // Also within kNearFraction of the strongest window: a strong change leaks
  // faint copies (filter sidelobes) to nearby distances, nearer ones included.
  float peak = 0.0f;
  for (float s : window_score_) peak = s > peak ? s : peak;
  const double bar = std::fmax(static_cast<double>(above) * still_score_, peak * kNearFraction);
  for (int i = 0; i < kWindows; ++i) {
    if (window_score_[static_cast<std::size_t>(i)] > bar) {
      return window_bin_[static_cast<std::size_t>(i)];
    }
  }
  return -1;
}

MotionDetector::MotionDetector(float alpha, float freeze_above)
    : alpha_(alpha), freeze_above_(freeze_above) {}

void MotionDetector::reset() {
  frames_ = 0;
  baseline_.fill(0.0f);
  noise_.fill(0.0f);
  ping_noise_.fill(0.0f);
  last_.fill(0.0f);
  prev_.fill(0.0f);
  still_score_ = 0.0;
  score_ = 0.0f;
  strongest_bin_ = 0;
}

void MotionDetector::update(const float* cir) {
  if (frames_ < kCalibrationFrames) {
    for (int k = 0; k < kRangeBins; ++k) {
      baseline_[static_cast<std::size_t>(k)] += cir[k] / kCalibrationFrames;
    }
    ++frames_;
  } else if (frames_ < 2 * kCalibrationFrames) {
    for (int k = 0; k < kRangeBins; ++k) {
      const auto i = static_cast<std::size_t>(k);
      const float r = cir[k] - baseline_[i];
      const float d = cir[k] - last_[i];  // last_ is still the previous CIR here
      noise_[i] += r * r / kCalibrationFrames;
      ping_noise_[i] += d * d / kCalibrationFrames;
    }
    ++frames_;
  } else {
    score_and_adapt(cir);
  }
  prev_ = last_;
  for (int k = 0; k < kRangeBins; ++k) last_[static_cast<std::size_t>(k)] = cir[k];
}

void MotionDetector::score_and_adapt(const float* cir) {
  // Score each window; keep the worst, and its loudest bin.
  float worst = 0.0f;
  int index = 0;
  for (int w = kGateStart; w + kWindowBins <= kRangeBins; w += kWindowBins / 2, ++index) {
    double change = 0.0, still = 0.0;
    float most = -1.0f;
    int most_bin = w;
    for (int k = w; k < w + kWindowBins; ++k) {
      const float r = cir[k] - baseline_[static_cast<std::size_t>(k)];
      change += static_cast<double>(r) * r;
      still += noise_[static_cast<std::size_t>(k)];
      if (r * r > most) most = r * r, most_bin = k;
    }
    const float s = static_cast<float>(change / (still > 1e-12 ? still : 1e-12));
    window_score_[static_cast<std::size_t>(index)] = s;
    window_bin_[static_cast<std::size_t>(index)] = most_bin;
    if (s > worst) worst = s, strongest_bin_ = most_bin;
  }
  if (frames_ < 3 * kCalibrationFrames) {
    still_score_ += static_cast<double>(worst) / kCalibrationFrames;
    ++frames_;
    if (frames_ == 3 * kCalibrationFrames && still_score_ < 1e-12) still_score_ = 1e-12;
    score_ = 0.0f;
    return;
  }
  score_ = static_cast<float>(worst / still_score_);
  if (score_ < freeze_above_) {
    for (int k = 0; k < kRangeBins; ++k) {
      float& b = baseline_[static_cast<std::size_t>(k)];
      b += alpha_ * (cir[k] - b);
    }
  }
}

void change_row(const MotionDetector& m, ChangeKind kind, int cols, uint8_t* out) {
  const float* noise = kind == ChangeKind::kRoom ? m.noise() : m.ping_noise();
  for (int x = 0; x < cols; ++x) {
    out[x] = 0;
    if (!m.calibrated()) continue;
    const int k0 = x * kRangeBins / cols;
    const int k1 = (x + 1) * kRangeBins / cols;
    float most = 0.0f;  // largest change power over that bin's noise
    for (int k = k0; k < k1; ++k) {
      const float c = kind == ChangeKind::kRoom ? m.residual(k) : m.ping_change(k);
      const float n = noise[k] > 1e-12f ? noise[k] : 1e-12f;
      most = std::fmax(most, c * c / n);
    }
    if (!(most >= kChangeFloor)) continue;
    int level = 0;  // 1 + floor(log2(most / kChangeFloor)), exactly
    std::frexp(most / kChangeFloor, &level);
    out[x] = static_cast<uint8_t>(level < kChangeLevels ? level : kChangeLevels - 1);
  }
}

void Waterfall::push(const uint8_t* row) {
  auto& dst = rows_[static_cast<std::size_t>(head_)];
  for (int x = 0; x < kCols; ++x) dst[static_cast<std::size_t>(x)] = row[x];
  head_ = (head_ + 1) % kRows;
  if (count_ < kRows) ++count_;
}

}  // namespace sonar
