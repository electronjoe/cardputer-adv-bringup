#include "app/keymap.hpp"
#include "check.hpp"
#include "drivers/tca8418.hpp"

namespace {
uint8_t event(uint8_t mrow, uint8_t mcol, bool pressed) {
  return static_cast<uint8_t>((pressed ? 0x80 : 0) | (mrow * 10 + mcol + 1));
}
}  // namespace

TEST(matrix_covers_layout_exactly_once) {
  bool seen[keymap::kRows][keymap::kCols] = {};
  for (uint8_t r = 0; r < tca8418::kMatrixRows; ++r) {
    for (uint8_t c = 0; c < tca8418::kMatrixCols; ++c) {
      hal::KeyEvent ev{};
      CHECK(tca8418::decode_event(event(r, c, true), ev));
      CHECK(ev.row < keymap::kRows && ev.col < keymap::kCols);
      CHECK(!seen[ev.row][ev.col]);
      seen[ev.row][ev.col] = true;
    }
  }
  for (auto& row : seen)
    for (bool s : row) CHECK(s);
}

TEST(press_and_release_bit) {
  hal::KeyEvent ev{};
  CHECK(tca8418::decode_event(event(0, 0, true), ev));
  CHECK(ev.pressed);
  CHECK(tca8418::decode_event(event(0, 0, false), ev));
  CHECK(!ev.pressed);
}

TEST(empty_fifo_and_gpio_events_rejected) {
  hal::KeyEvent ev{};
  CHECK(!tca8418::decode_event(0x00, ev));
  CHECK(!tca8418::decode_event(0x80, ev));
  CHECK(!tca8418::decode_event(0x80 | 97, ev));          // GPIO event range
  CHECK(!tca8418::decode_event(event(0, 8, true), ev));  // column outside 7x8 matrix
}

TEST(matches_m5cardputer_remap) {
  // From M5Cardputer's TCA8418KeyboardReader::remap: matrix (r, c) ->
  // logical row c % 4, logical col r * 2 + (c > 3).
  hal::KeyEvent ev{};
  CHECK(tca8418::decode_event(event(6, 7, true), ev));
  CHECK_EQ(int(ev.row), 3);
  CHECK_EQ(int(ev.col), 13);
  CHECK_EQ(keymap::translate(ev.row, ev.col, false), ' ');  // bottom-right is space
}
