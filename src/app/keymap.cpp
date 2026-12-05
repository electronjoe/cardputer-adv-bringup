#include "keymap.hpp"

namespace keymap {
namespace {

using K = Key;

// clang-format off
const Key kLayout[kRows][kCols] = {
  { K{'`','~'}, K{'1','!'}, K{'2','@'}, K{'3','#'}, K{'4','$'}, K{'5','%'}, K{'6','^'},
    K{'7','&'}, K{'8','*'}, K{'9','('}, K{'0',')'}, K{'-','_'}, K{'=','+'}, K{kBackspace,kBackspace} },
  { K{kTab,kTab}, K{'q','Q'}, K{'w','W'}, K{'e','E'}, K{'r','R'}, K{'t','T'}, K{'y','Y'},
    K{'u','U'}, K{'i','I'}, K{'o','O'}, K{'p','P'}, K{'[','{'}, K{']','}'}, K{'\\','|'} },
  { K{kFn,kFn}, K{kShift,kShift}, K{'a','A'}, K{'s','S'}, K{'d','D'}, K{'f','F'}, K{'g','G'},
    K{'h','H'}, K{'j','J'}, K{'k','K'}, K{'l','L'}, K{';',':'}, K{'\'','"'}, K{kEnter,kEnter} },
  { K{kCtrl,kCtrl}, K{kOpt,kOpt}, K{kAlt,kAlt}, K{'z','Z'}, K{'x','X'}, K{'c','C'}, K{'v','V'},
    K{'b','B'}, K{'n','N'}, K{'m','M'}, K{',','<'}, K{'.','>'}, K{'/','?'}, K{' ',' '} },
};
// clang-format on

const Key kEmpty{kNone, kNone};

}  // namespace

const Key& at(uint8_t row, uint8_t col) {
  if (row >= kRows || col >= kCols) return kEmpty;
  return kLayout[row][col];
}

char translate(uint8_t row, uint8_t col, bool shift) {
  const Key& k = at(row, col);
  return shift ? k.shifted : k.normal;
}

bool is_modifier(char c) { return c == kFn || c == kShift || c == kCtrl || c == kOpt || c == kAlt; }

bool find(char ch, uint8_t& row, uint8_t& col, bool& needs_shift) {
  if (ch == kNone) return false;
  for (uint8_t r = 0; r < kRows; ++r) {
    for (uint8_t c = 0; c < kCols; ++c) {
      if (kLayout[r][c].normal == ch) {
        row = r, col = c, needs_shift = false;
        return true;
      }
    }
  }
  for (uint8_t r = 0; r < kRows; ++r) {
    for (uint8_t c = 0; c < kCols; ++c) {
      if (kLayout[r][c].shifted == ch) {
        row = r, col = c, needs_shift = true;
        return true;
      }
    }
  }
  return false;
}

bool find_code(char code, uint8_t& row, uint8_t& col) {
  bool shift = false;
  return find(code, row, col, shift) && !shift;
}

}  // namespace keymap
