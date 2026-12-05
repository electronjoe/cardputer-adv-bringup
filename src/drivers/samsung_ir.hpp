// Samsung TV infrared remote codes ("Samsung32"), as pure data with no I/O,
// so the timings are unit-tested on the host. The firmware turns the pulses
// into a 38 kHz signal on the IR LED (firmware/main/main.cpp).
//
// Frame: a 4.5 ms mark and 4.5 ms space, then 32 bits, then a 560 us stop
// mark. Each bit is a 560 us mark followed by a 1690 us space (1) or a 560 us
// space (0). The four bytes are address, address, command, ~command, each sent
// least-significant bit first. A held button repeats the whole frame every
// 108 ms. Samsung TVs use address 0x07.
//
// Sources: published Samsung TV code tables (LIRC, IRDB). Code-table notation
// prints the 32 bits in the order sent: "E0E040BF" is address 0x07 with
// command 0x02 (power toggle). Not yet checked against a TV (see
// resources/HARDWARE.md).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hal/hal.hpp"

namespace samsung_ir {

constexpr uint32_t kCarrierHz = 38000;
constexpr uint16_t kHeaderMarkUs = 4500;
constexpr uint16_t kHeaderSpaceUs = 4500;
constexpr uint16_t kBitMarkUs = 560;
constexpr uint16_t kOneSpaceUs = 1690;
constexpr uint16_t kZeroSpaceUs = 560;
constexpr uint32_t kFramePeriodUs = 108000;
constexpr uint8_t kTvAddress = 0x07;

// The longest frame (all ones) still leaves a gap before the next one, and the
// shortest frame's gap fits in a pulse's 16-bit space.
static_assert(kHeaderMarkUs + kHeaderSpaceUs + 32u * (kBitMarkUs + kOneSpaceUs) + kBitMarkUs <
              kFramePeriodUs);
static_assert(kFramePeriodUs -
                  (kHeaderMarkUs + kHeaderSpaceUs + 32u * 2u * kBitMarkUs + kBitMarkUs) <=
              0xFFFF);

namespace cmd {
constexpr uint8_t kPower = 0x02;  // toggle (the red button)
constexpr uint8_t kPowerOn = 0x99;
constexpr uint8_t kPowerOff = 0x98;
constexpr uint8_t kVolumeUp = 0x07;
constexpr uint8_t kVolumeDown = 0x0B;
constexpr uint8_t kMute = 0x0F;
constexpr uint8_t kSource = 0x01;
}  // namespace cmd

// Header + 32 bits + stop mark. The stop mark's space pads the frame to
// kFramePeriodUs, so frames can be sent back to back.
constexpr std::size_t kFramePulses = 34;
using Frame = std::array<hal::IrPulse, kFramePulses>;

inline Frame encode(uint8_t command, uint8_t address = kTvAddress) {
  Frame f{};
  f[0] = {kHeaderMarkUs, kHeaderSpaceUs};
  const uint8_t bytes[4] = {address, address, command, static_cast<uint8_t>(~command)};
  uint32_t total = kHeaderMarkUs + kHeaderSpaceUs;
  for (int i = 0; i < 32; ++i) {
    const bool one = (bytes[i / 8] >> (i % 8)) & 1;
    f[1 + i] = {kBitMarkUs, one ? kOneSpaceUs : kZeroSpaceUs};
    total += f[1 + i].mark_us + f[1 + i].space_us;
  }
  total += kBitMarkUs;
  f[kFramePulses - 1] = {kBitMarkUs, static_cast<uint16_t>(kFramePeriodUs - total)};
  return f;
}

// The code as code tables print it: the 32 bits in the order sent, first bit
// at the top. code_word(cmd::kPower) == 0xE0E040BF.
inline uint32_t code_word(uint8_t command, uint8_t address = kTvAddress) {
  const uint8_t bytes[4] = {address, address, command, static_cast<uint8_t>(~command)};
  uint32_t word = 0;
  for (int i = 0; i < 32; ++i) word = (word << 1) | ((bytes[i / 8] >> (i % 8)) & 1u);
  return word;
}

// Read a frame's 32 bits back in code-table order. Returns false unless the
// pulses have Samsung's header, bit and stop timings (within +-25%).
inline bool decode_word(const hal::IrPulse* p, std::size_t n, uint32_t& word) {
  auto near = [](uint32_t actual, uint32_t expected) {
    return actual * 4 >= expected * 3 && actual * 4 <= expected * 5;
  };
  if (n != kFramePulses) return false;
  if (!near(p[0].mark_us, kHeaderMarkUs) || !near(p[0].space_us, kHeaderSpaceUs)) return false;
  word = 0;
  for (std::size_t i = 1; i <= 32; ++i) {
    if (!near(p[i].mark_us, kBitMarkUs)) return false;
    if (near(p[i].space_us, kOneSpaceUs))
      word = (word << 1) | 1u;
    else if (near(p[i].space_us, kZeroSpaceUs))
      word <<= 1;
    else
      return false;
  }
  return near(p[kFramePulses - 1].mark_us, kBitMarkUs);
}

}  // namespace samsung_ir
