#include "spectrum.hpp"

#include <cmath>

namespace spectrum {
namespace {

// cos and sin of 2*pi/kFftSize. The unit circle is built by repeated rotation
// (in double) so no platform sin/cos is involved.
constexpr double kCosStep = 0.99969881869620425;
constexpr double kSinStep = 0.024541228522912288;

// A full-scale sine (amplitude 32767) through the Hann window puts
// (32767 * N / 4)^2 of power in its peak bin: that is 0 dBFS.
constexpr double kFullScale = 32767.0 * kFftSize / 4.0;
constexpr float kFullScalePower = static_cast<float>(kFullScale * kFullScale);

}  // namespace

float db10(float x) {
  if (!(x > 0.0f)) return kFloorDb;
  int exp = 0;
  const double m = std::frexp(static_cast<double>(x), &exp);  // x = m * 2^exp, m in [0.5, 1)
  // ln(m) = 2 * atanh(t), t = (m - 1) / (m + 1), |t| <= 1/3.
  const double t = (m - 1.0) / (m + 1.0);
  const double t2 = t * t;
  const double ln_m =
      2.0 * t * (1.0 + t2 * (1.0 / 3 + t2 * (1.0 / 5 + t2 * (1.0 / 7 + t2 * (1.0 / 9)))));
  constexpr double kLn2 = 0.69314718055994531;
  constexpr double kDbPerLn = 4.3429448190325182;  // 10 / ln(10)
  const double db = kDbPerLn * (ln_m + exp * kLn2);
  return db < kFloorDb ? kFloorDb : static_cast<float>(db);
}

int band_of_hz(uint32_t hz) {
  const uint32_t bin = (hz * kFftSize + kSampleRateHz / 2) / kSampleRateHz;
  for (int b = 0; b < kBands; ++b) {
    if (bin >= static_cast<uint32_t>(kBandEdges[static_cast<std::size_t>(b)]) &&
        bin < static_cast<uint32_t>(kBandEdges[static_cast<std::size_t>(b) + 1])) {
      return b;
    }
  }
  return -1;
}

Analyzer::Analyzer() {
  double c = 1.0, s = 0.0;
  std::array<double, kFftSize> circle_cos{};
  for (int k = 0; k < kFftSize; ++k) {
    circle_cos[static_cast<std::size_t>(k)] = c;
    if (k < kFftSize / 2) {
      cos_[static_cast<std::size_t>(k)] = static_cast<float>(c);
      sin_[static_cast<std::size_t>(k)] = static_cast<float>(s);
    }
    const double nc = c * kCosStep - s * kSinStep;
    s = s * kCosStep + c * kSinStep;
    c = nc;
  }
  for (std::size_t n = 0; n < window_.size(); ++n) {
    window_[n] = static_cast<float>(0.5 - 0.5 * circle_cos[n]);  // Hann
  }
  clear();
}

void Analyzer::clear() {
  ring_.fill(0);
  head_ = 0;
  band_db_.fill(kFloorDb);
  level_db_ = kFloorDb;
  peak_hz_ = 0;
}

void Analyzer::push(const int16_t* samples, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    ring_[head_] = samples[i];
    head_ = (head_ + 1) % ring_.size();
  }
}

void Analyzer::compute() {
  constexpr std::size_t n = kFftSize;

  // Oldest sample first, DC removed, windowed, in bit-reversed order.
  float mean = 0.0f;
  for (int16_t v : ring_) mean += v;
  mean /= static_cast<float>(n);
  for (std::size_t i = 0; i < n; ++i) {
    std::size_t rev = 0;
    for (std::size_t bit = 1, r = n >> 1; bit < n; bit <<= 1, r >>= 1) {
      if (i & bit) rev |= r;
    }
    const float v = static_cast<float>(ring_[(head_ + i) % n]) - mean;
    re_[rev] = v * window_[i];
    im_[rev] = 0.0f;
  }

  // Iterative radix-2 FFT.
  for (std::size_t len = 2; len <= n; len <<= 1) {
    const std::size_t half = len / 2;
    const std::size_t step = n / len;
    for (std::size_t start = 0; start < n; start += len) {
      for (std::size_t k = 0; k < half; ++k) {
        const float wr = cos_[k * step];
        const float wi = -sin_[k * step];
        const std::size_t a = start + k;
        const std::size_t b = a + half;
        const float tr = re_[b] * wr - im_[b] * wi;
        const float ti = re_[b] * wi + im_[b] * wr;
        re_[b] = re_[a] - tr;
        im_[b] = im_[a] - ti;
        re_[a] += tr;
        im_[a] += ti;
      }
    }
  }

  float total = 0.0f;
  float peak = 0.0f;
  std::size_t peak_bin = 0;
  for (int b = 0; b < kBands; ++b) {
    float power = 0.0f;
    for (int k = kBandEdges[static_cast<std::size_t>(b)];
         k < kBandEdges[static_cast<std::size_t>(b) + 1]; ++k) {
      const std::size_t i = static_cast<std::size_t>(k);
      const float p = re_[i] * re_[i] + im_[i] * im_[i];
      power += p;
      if (p > peak) peak = p, peak_bin = i;
    }
    total += power;
    band_db_[static_cast<std::size_t>(b)] = db10(power / kFullScalePower);
  }
  level_db_ = db10(total / kFullScalePower);
  // Anything quieter than ~-100 dBFS is rounding noise, not sound.
  peak_hz_ = db10(peak / kFullScalePower) > -100.0f
                 ? static_cast<uint32_t>(peak_bin * kSampleRateHz / n)
                 : 0;
}

}  // namespace spectrum
