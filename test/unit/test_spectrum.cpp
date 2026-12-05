#include <cmath>
#include <vector>

#include "app/spectrum.hpp"
#include "check.hpp"

using namespace spectrum;

namespace {

std::vector<int16_t> sine(double hz, double amplitude, int count = kFftSize) {
  std::vector<int16_t> s(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    s[static_cast<std::size_t>(i)] = static_cast<int16_t>(
        std::lround(amplitude * std::sin(2.0 * M_PI * hz * i / kSampleRateHz)));
  }
  return s;
}

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

int loudest_band(const Analyzer& a) {
  int best = 0;
  for (int b = 1; b < kBands; ++b)
    if (a.band_db(b) > a.band_db(best)) best = b;
  return best;
}

}  // namespace

TEST(db10_matches_log10) {
  for (float x : {1.0f, 10.0f, 0.5f, 1e-3f, 3.7e-9f, 12345.0f}) {
    CHECK(near(db10(x), static_cast<float>(10.0 * std::log10(x)), 0.001f));
  }
  CHECK_EQ(db10(0.0f), kFloorDb);
  CHECK_EQ(db10(-1.0f), kFloorDb);
}

TEST(band_edges_cover_every_bin_once) {
  CHECK_EQ(kBandEdges.front(), 1);
  CHECK_EQ(kBandEdges.back(), kFftSize / 2 + 1);
  for (int b = 0; b < kBands; ++b)
    CHECK(kBandEdges[static_cast<std::size_t>(b)] < kBandEdges[static_cast<std::size_t>(b) + 1]);
  CHECK_EQ(band_of_hz(1000), 15);  // bin 16
  CHECK_EQ(band_of_hz(4000), 24);  // bin 64
  CHECK_EQ(band_of_hz(0), -1);     // DC is not shown
}

TEST(silence_reads_as_the_floor) {
  Analyzer a;
  const std::vector<int16_t> zeros(kFftSize, 0);
  a.push(zeros.data(), zeros.size());
  a.compute();
  for (int b = 0; b < kBands; ++b) CHECK_EQ(a.band_db(b), kFloorDb);
  CHECK_EQ(a.peak_hz(), 0u);
}

TEST(full_scale_1k_sine_is_about_0_dbfs_in_its_band) {
  Analyzer a;
  const auto s = sine(1000, 32767);
  a.push(s.data(), s.size());
  a.compute();
  CHECK_EQ(loudest_band(a), band_of_hz(1000));
  CHECK_EQ(a.peak_hz(), 1000u);
  // The Hann window spreads the tone over 3 bins (+1.76 dB of total power),
  // and the 1 kHz band is one bin wide, so it reads 0 dB.
  CHECK(near(a.band_db(band_of_hz(1000)), 0.0f, 0.1f));
  CHECK(near(a.level_db(), 1.76f, 0.1f));
}

TEST(half_amplitude_is_6_db_lower) {
  Analyzer full, half;
  const auto s1 = sine(4000, 32767), s2 = sine(4000, 16384);
  full.push(s1.data(), s1.size());
  half.push(s2.data(), s2.size());
  full.compute();
  half.compute();
  const int b = band_of_hz(4000);
  CHECK_EQ(loudest_band(half), b);
  CHECK(near(full.band_db(b) - half.band_db(b), 6.02f, 0.05f));
}

TEST(dc_offset_is_ignored) {
  Analyzer a;
  const std::vector<int16_t> dc(kFftSize, 5000);
  a.push(dc.data(), dc.size());
  a.compute();
  for (int b = 0; b < kBands; ++b) CHECK_EQ(a.band_db(b), kFloorDb);
}

TEST(only_the_latest_samples_count) {
  Analyzer a;
  const auto loud = sine(500, 20000, 1000);
  const std::vector<int16_t> zeros(kFftSize, 0);
  a.push(loud.data(), loud.size());
  a.push(zeros.data(), zeros.size());
  a.compute();
  CHECK_EQ(a.peak_hz(), 0u);
}
