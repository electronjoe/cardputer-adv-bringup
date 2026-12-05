// Logical Cardputer keyboard layout (4 rows x 14 columns), as printed on the keys.
//
// Source: the original Cardputer layout; the ADV keeps the same keycaps.
// The ADV's TCA8418 reports its own row/column numbers; the device keyboard
// driver translates those into these logical coordinates.
// See resources/HARDWARE.md (keyboard section) before changing anything here.
#pragma once

#include <cstdint>

namespace keymap {

constexpr int kRows = 4;
constexpr int kCols = 14;

// Non-printing keys. Printable keys use their ASCII value.
enum : char {
  kNone = 0,
  kFn = 0x01,
  kShift = 0x02,
  kCtrl = 0x03,
  kOpt = 0x04,
  kAlt = 0x05,
  kBackspace = '\b',
  kTab = '\t',
  kEnter = '\n',
};

struct Key {
  char normal;
  char shifted;
};

const Key& at(uint8_t row, uint8_t col);

// The character a key produces, or kNone if out of range.
char translate(uint8_t row, uint8_t col, bool shift);

bool is_modifier(char c);

// Reverse lookup, used by the simulator to type text.
// Returns false if no key produces `ch`.
bool find(char ch, uint8_t& row, uint8_t& col, bool& needs_shift);

// Reverse lookup for a modifier or other non-printing key code.
bool find_code(char code, uint8_t& row, uint8_t& col);

}  // namespace keymap
