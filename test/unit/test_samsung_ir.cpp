#include "check.hpp"
#include "drivers/samsung_ir.hpp"

using namespace samsung_ir;

namespace {

uint32_t frame_us(const Frame& f) {
  uint32_t total = 0;
  for (const hal::IrPulse& p : f) total += p.mark_us + p.space_us;
  return total;
}

}  // namespace

// The codes as published Samsung code tables print them.
TEST(code_words_match_published_tables) {
  CHECK_EQ(code_word(cmd::kPower), 0xE0E040BFu);
  CHECK_EQ(code_word(cmd::kPowerOn), 0xE0E09966u);
  CHECK_EQ(code_word(cmd::kPowerOff), 0xE0E019E6u);
  CHECK_EQ(code_word(cmd::kVolumeUp), 0xE0E0E01Fu);
  CHECK_EQ(code_word(cmd::kVolumeDown), 0xE0E0D02Fu);
  CHECK_EQ(code_word(cmd::kMute), 0xE0E0F00Fu);
  CHECK_EQ(code_word(cmd::kSource), 0xE0E0807Fu);
}

TEST(frame_has_header_bits_and_stop) {
  const Frame f = encode(cmd::kPower);
  CHECK_EQ(f[0].mark_us, 4500);
  CHECK_EQ(f[0].space_us, 4500);
  // Address 0x07, LSB first: 1 1 1 0 0 0 0 0.
  CHECK_EQ(f[1].space_us, kOneSpaceUs);
  CHECK_EQ(f[3].space_us, kOneSpaceUs);
  CHECK_EQ(f[4].space_us, kZeroSpaceUs);
  for (std::size_t i = 1; i < kFramePulses; ++i) CHECK_EQ(f[i].mark_us, kBitMarkUs);
}

TEST(frames_last_exactly_one_period) {
  for (uint8_t c :
       {cmd::kPower, cmd::kPowerOn, cmd::kPowerOff, cmd::kMute, uint8_t{0x00}, uint8_t{0xFF}}) {
    CHECK_EQ(frame_us(encode(c)), kFramePeriodUs);
  }
}

TEST(decode_reads_back_what_encode_wrote) {
  for (int c = 0; c < 256; ++c) {
    const Frame f = encode(static_cast<uint8_t>(c));
    uint32_t word = 0;
    CHECK(decode_word(f.data(), f.size(), word));
    CHECK_EQ(word, code_word(static_cast<uint8_t>(c)));
  }
}

TEST(decode_rejects_non_samsung_timings) {
  Frame f = encode(cmd::kPower);
  uint32_t word = 0;
  f[0].mark_us = 9000;  // NEC header, not Samsung
  CHECK(!decode_word(f.data(), f.size(), word));
  CHECK(!decode_word(f.data(), f.size() - 1, word));
}
