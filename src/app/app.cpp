#include "app.hpp"

#include <cstdio>
#include <utility>

#include "keymap.hpp"

App::App(hal::Clock& clock, hal::Keyboard& keyboard, hal::Power& power)
    : clock_(clock), keyboard_(keyboard), power_(power) {}

namespace {

std::string tail(std::string s, std::size_t max) {
  if (s.size() > max) s.erase(0, s.size() - max);
  return s;
}

}  // namespace

void App::set_build_info(std::string version, std::string image_hash) {
  build_version_ = tail(std::move(version), kMaxBuildLabel);
  build_hash_ = tail(std::move(image_hash), kMaxBuildLabel);
}

void App::update() {
  hal::KeyEvent ev{};
  while (keyboard_.poll(ev)) on_key(ev);
}

void App::on_key(const hal::KeyEvent& ev) {
  const char base = keymap::translate(ev.row, ev.col, false);
  if (base == keymap::kShift) {
    shift_held_ = ev.pressed;
    return;
  }
  if (!ev.pressed || keymap::is_modifier(base) || base == keymap::kNone) return;

  const char ch = keymap::translate(ev.row, ev.col, shift_held_);
  if (ch == keymap::kBackspace) {
    if (!typed_.empty()) typed_.pop_back();
  } else if (ch == keymap::kEnter) {
    typed_.clear();
  } else if (ch >= ' ' && ch <= '~') {
    if (typed_.size() >= kMaxTyped) typed_.erase(0, 1);
    typed_.push_back(ch);
  }
}

void App::render(lgfx::LGFX_Sprite& c) const {
  constexpr uint16_t kBg = 0x0010;      // dark navy (RGB565)
  constexpr uint16_t kAccent = 0xFD20;  // orange
  constexpr uint16_t kDim = 0x8410;     // grey

  c.fillScreen(kBg);
  c.drawRect(0, 0, kWidth, kHeight, kAccent);  // 1px border: catches panel offset bugs

  c.setTextDatum(lgfx::top_left);
  c.setFont(&fonts::FreeSansBold9pt7b);
  c.setTextColor(TFT_WHITE, kBg);
  c.drawString("Hello, Cardputer ADV", 8, 8);

  char line[48];
  c.setFont(&fonts::Font2);
  c.setTextColor(kDim, kBg);

  const uint32_t ms = clock_.millis();
  std::snprintf(line, sizeof line, "uptime %lu.%lus", static_cast<unsigned long>(ms / 1000),
                static_cast<unsigned long>((ms / 100) % 10));
  c.drawString(line, 8, 36);

  const int batt = power_.battery_percent();
  if (batt < 0) {
    std::snprintf(line, sizeof line, "battery --");
  } else {
    std::snprintf(line, sizeof line, "battery %d%%", batt);
  }
  c.drawString(line, 8, 54);

  c.setTextDatum(lgfx::top_right);
  if (!build_version_.empty()) c.drawString(build_version_.c_str(), kWidth - 8, 36);
  if (!build_hash_.empty()) c.drawString(("img " + build_hash_).c_str(), kWidth - 8, 54);
  c.setTextDatum(lgfx::top_left);

  c.drawFastHLine(8, 82, kWidth - 16, kDim);
  c.setTextColor(kAccent, kBg);
  c.drawString(">", 8, 92);
  c.setTextColor(TFT_WHITE, kBg);
  std::string shown = typed_ + "_";
  c.drawString(shown.c_str(), 20, 92);

  c.setTextColor(kDim, kBg);
  c.drawString(shift_held_ ? "SHIFT" : "type something", 8, 114);
}
