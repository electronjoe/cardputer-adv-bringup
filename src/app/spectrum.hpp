// Energy spectrum of microphone audio: a 256-point FFT over the latest
// samples, grouped into 28 roughly log-spaced bands, in dB relative to a
// full-scale sine (dBFS).
//
// Portable and deterministic: only + - * / and frexp (no sin/cos/log from the
// C library, whose last bits differ between platforms), so the simulator draws
// the same pixels on macOS and Linux.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace spectrum {

constexpr int kFftSize = 256;
constexpr uint32_t kSampleRateHz = 16000;  // bin width 62.5 Hz, top 8 kHz
constexpr int kBands = 28;
constexpr float kFloorDb = -120.0f;  // what silence reads as

// Band b covers FFT bins [kBandEdges[b], kBandEdges[b + 1]). Below 1 kHz a
// band is one bin (62.5 Hz) wide: the FFT can't resolve finer.
constexpr std::array<int, kBands + 1> kBandEdges = {1,  2,  3,  4,  5,  6,  7,  8,   9,  10,
                                                    11, 12, 13, 14, 15, 16, 17, 19,  23, 27,
                                                    32, 38, 45, 54, 64, 76, 91, 108, 129};

// 10 * log10(x) for x > 0, without the C library (within 0.001 dB).
float db10(float x);

// The band holding frequency `hz`, or -1 if it is outside 62.5 Hz..8 kHz.
int band_of_hz(uint32_t hz);

class Analyzer {
 public:
  Analyzer();

  // Append mono samples (16 kHz). Only the latest kFftSize are kept.
  void push(const int16_t* samples, std::size_t count);
  // Recompute the spectrum from the latest kFftSize samples.
  void compute();
  // Forget all samples (the spectrum reads as silence).
  void clear();

  float band_db(int band) const { return band_db_[static_cast<std::size_t>(band)]; }
  // Whole-spectrum level (excluding DC), dBFS.
  float level_db() const { return level_db_; }
  // Centre frequency of the loudest bin, 0 when silent.
  uint32_t peak_hz() const { return peak_hz_; }

 private:
  std::array<int16_t, kFftSize> ring_{};
  std::size_t head_ = 0;  // next write position in ring_
  std::array<float, kFftSize> window_{};
  std::array<float, kFftSize / 2> cos_{};
  std::array<float, kFftSize / 2> sin_{};
  std::array<float, kFftSize> re_{};
  std::array<float, kFftSize> im_{};
  std::array<float, kBands> band_db_{};
  float level_db_ = kFloorDb;
  uint32_t peak_hz_ = 0;
};

}  // namespace spectrum
