#include "app/keymap.hpp"
#include "check.hpp"

TEST(translate_letters_and_shift) {
  uint8_t row, col;
  bool shift;
  CHECK(keymap::find('a', row, col, shift));
  CHECK_EQ(keymap::translate(row, col, false), 'a');
  CHECK_EQ(keymap::translate(row, col, true), 'A');
  CHECK(!shift);
}

TEST(find_shifted_symbol) {
  uint8_t row, col;
  bool shift;
  CHECK(keymap::find('!', row, col, shift));
  CHECK(shift);
  CHECK_EQ(keymap::translate(row, col, false), '1');
}

TEST(every_printable_ascii_is_typeable) {
  for (char ch = ' '; ch <= '~'; ++ch) {
    uint8_t row, col;
    bool shift;
    if (!keymap::find(ch, row, col, shift)) {
      std::fprintf(stderr, "  cannot type 0x%02x '%c'\n", ch, ch);
      CHECK(false);
    }
  }
}

TEST(out_of_range_is_none) {
  CHECK_EQ(keymap::translate(4, 0, false), keymap::kNone);
  CHECK_EQ(keymap::translate(0, 14, false), keymap::kNone);
}

TEST(modifiers_are_modifiers) {
  uint8_t row, col;
  CHECK(keymap::find_code(keymap::kShift, row, col));
  CHECK(keymap::is_modifier(keymap::translate(row, col, false)));
  CHECK(!keymap::is_modifier('a'));
}
