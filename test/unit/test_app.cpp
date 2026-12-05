#include "app/app.hpp"
#include "app/keymap.hpp"
#include "check.hpp"
#include "sim/sim_hal.hpp"

namespace {

struct Fixture {
  sim::VirtualClock clock;
  sim::ScriptedKeyboard keyboard;
  sim::FakePower power;
  App app{clock, keyboard, power};

  void press(char code, bool down) {
    uint8_t row, col;
    bool shift;
    keymap::find(code, row, col, shift);
    keyboard.push({row, col, down});
  }
  void tap(char ch) {
    press(ch, true);
    press(ch, false);
  }
};

}  // namespace

TEST(typing_appends_characters) {
  Fixture f;
  f.tap('h');
  f.tap('i');
  f.app.update();
  CHECK_EQ(f.app.typed(), std::string("hi"));
}

TEST(shift_uppercases_while_held) {
  Fixture f;
  f.press(keymap::kShift, true);
  f.tap('a');
  f.press(keymap::kShift, false);
  f.tap('a');
  f.app.update();
  CHECK_EQ(f.app.typed(), std::string("Aa"));
  CHECK(!f.app.shift_held());
}

TEST(backspace_and_enter) {
  Fixture f;
  f.tap('a');
  f.tap('b');
  f.tap(keymap::kBackspace);
  f.app.update();
  CHECK_EQ(f.app.typed(), std::string("a"));
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK_EQ(f.app.typed(), std::string(""));
}

TEST(typed_text_is_bounded) {
  Fixture f;
  for (std::size_t i = 0; i < App::kMaxTyped + 5; ++i) f.tap('x');
  f.tap('y');
  f.app.update();
  CHECK_EQ(f.app.typed().size(), App::kMaxTyped);
  CHECK_EQ(f.app.typed().back(), 'y');
}

TEST(build_info_is_stored_and_keeps_its_tail) {
  Fixture f;
  CHECK_EQ(f.app.build_version(), std::string(""));
  f.app.set_build_info("65bd27c-dirty", "1a2b3c4d");
  CHECK_EQ(f.app.build_version(), std::string("65bd27c-dirty"));
  CHECK_EQ(f.app.build_hash(), std::string("1a2b3c4d"));

  f.app.set_build_info("v1.2.3-14-g65bd27c-dirty", "1a2b3c4d");
  CHECK_EQ(f.app.build_version().size(), App::kMaxBuildLabel);
  CHECK_EQ(f.app.build_version(), std::string("4-g65bd27c-dirty"));
}
