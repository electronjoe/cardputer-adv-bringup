// TCA8418 keyboard controller on the Cardputer ADV: register map and the pure
// event decoding, kept free of I2C so it is unit-tested on the host.
// The I2C side lives in firmware/main/main.cpp.
//
// Sources (see resources/HARDWARE.md):
//  - TI TCA8418 datasheet (registers, KEY_EVENT_A format)
//  - M5Cardputer 1.2.0 src/utility/Keyboard/KeyboardReader/TCA8418.cpp
//    (7x8 matrix, remap to the 4x14 Cardputer layout)
#pragma once

#include <cstdint>

#include "hal/hal.hpp"

namespace tca8418 {

constexpr uint8_t kAddress = 0x34;  // internal I2C bus (SDA G8, SCL G9)

namespace reg {
constexpr uint8_t kCfg = 0x01;
constexpr uint8_t kIntStat = 0x02;
constexpr uint8_t kKeyLckEc = 0x03;   // low 4 bits: events waiting in the FIFO
constexpr uint8_t kKeyEventA = 0x04;  // FIFO head; 0 when empty
constexpr uint8_t kKpGpio1 = 0x1D;    // rows used by the keypad
constexpr uint8_t kKpGpio2 = 0x1E;    // columns 0-7 used by the keypad
constexpr uint8_t kKpGpio3 = 0x1F;    // columns 8-9
}  // namespace reg

// The ADV wires its 56 keys as a 7-row x 8-column matrix.
constexpr uint8_t kMatrixRows = 7;
constexpr uint8_t kMatrixCols = 8;

// Decode one KEY_EVENT_A byte: bit 7 = pressed, bits 6..0 = key number
// (1-based, number = row * 10 + col + 1). Translates the matrix position into
// logical layout coordinates (see src/app/keymap.hpp).
// Returns false for an empty FIFO (0) or a non-keypad (GPIO) event.
inline bool decode_event(uint8_t raw, hal::KeyEvent& out) {
  const uint8_t number = raw & 0x7F;
  if (number == 0) return false;
  const uint8_t index = number - 1;
  const uint8_t mrow = index / 10;
  const uint8_t mcol = index % 10;
  if (mrow >= kMatrixRows || mcol >= kMatrixCols) return false;
  out.row = mcol % 4;
  out.col = static_cast<uint8_t>(mrow * 2 + (mcol > 3 ? 1 : 0));
  out.pressed = (raw & 0x80) != 0;
  return true;
}

}  // namespace tca8418
