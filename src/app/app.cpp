#include "app.hpp"

#include <cstdio>
#include <utility>

#include "drivers/samsung_ir.hpp"
#include "keymap.hpp"

App::App(hal::Clock& clock, hal::Keyboard& keyboard, hal::Power& power, hal::IrTransmitter& ir)
    : clock_(clock), keyboard_(keyboard), power_(power), ir_(ir) {}

namespace {

constexpr uint16_t kBg = 0x0010;      // dark navy (RGB565)
constexpr uint16_t kAccent = 0xFD20;  // orange
constexpr uint16_t kDim = 0x8410;     // grey
constexpr uint16_t kError = 0xF800;   // red

std::string tail(std::string s, std::size_t max) {
  if (s.size() > max) s.erase(0, s.size() - max);
  return s;
}

// TV remote buttons, by unshifted key.
struct IrButton {
  char key;
  uint8_t command;
  const char* label;
};

constexpr IrButton kIrButtons[] = {
    {'1', samsung_ir::cmd::kPowerOn, "power on"},
    {'0', samsung_ir::cmd::kPowerOff, "power off"},
    {'p', samsung_ir::cmd::kPower, "power toggle"},
    {'=', samsung_ir::cmd::kVolumeUp, "volume up"},
    {'-', samsung_ir::cmd::kVolumeDown, "volume down"},
    {'m', samsung_ir::cmd::kMute, "mute"},
    {'s', samsung_ir::cmd::kSource, "source"},
};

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

  if (ir_mode_) {
    on_ir_key(base);
    return;
  }

  const char ch = keymap::translate(ev.row, ev.col, shift_held_);
  if (ch == keymap::kBackspace) {
    if (!typed_.empty()) typed_.pop_back();
  } else if (ch == keymap::kEnter) {
    if (typed_ == "ir" || typed_ == "IR") ir_mode_ = true;
    typed_.clear();
  } else if (ch >= ' ' && ch <= '~') {
    if (typed_.size() >= kMaxTyped) typed_.erase(0, 1);
    typed_.push_back(ch);
  }
}

void App::on_ir_key(char base) {
  if (base == keymap::kBackspace) {
    ir_mode_ = false;
    return;
  }
  for (const IrButton& b : kIrButtons) {
    if (b.key != base) continue;
    const samsung_ir::Frame frame = samsung_ir::encode(b.command);
    ir_ok_ = ir_.send(frame.data(), frame.size(), samsung_ir::kCarrierHz, kIrRepeats);
    ir_label_ = b.label;
    ir_code_ = samsung_ir::code_word(b.command);
    ++ir_sends_;
    return;
  }
}

void App::render(lgfx::LGFX_Sprite& c) const {
  c.fillScreen(kBg);
  c.drawRect(0, 0, kWidth, kHeight, kAccent);  // 1px border: catches panel offset bugs
  if (ir_mode_) {
    render_ir(c);
    return;
  }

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
  c.drawString(shift_held_ ? "SHIFT" : "type something (ir+enter: TV)", 8, 114);
}

void App::render_ir(lgfx::LGFX_Sprite& c) const {
  c.setTextDatum(lgfx::top_left);
  c.setFont(&fonts::FreeSansBold9pt7b);
  c.setTextColor(TFT_WHITE, kBg);
  c.drawString("Samsung TV remote", 8, 8);

  c.setFont(&fonts::Font2);
  c.setTextColor(kDim, kBg);
  c.drawString("1 on    0 off    p power", 8, 32);
  c.drawString("= vol+   - vol-   m mute", 8, 48);
  c.drawString("s source        del: back", 8, 64);

  c.drawFastHLine(8, 84, kWidth - 16, kDim);
  char line[48];
  if (ir_label_ == nullptr) {
    c.setTextColor(TFT_WHITE, kBg);
    c.drawString("press a key, aim at the TV", 8, 92);
  } else {
    c.setTextColor(ir_ok_ ? TFT_WHITE : kError, kBg);
    std::snprintf(line, sizeof line, "%s %s", ir_ok_ ? "sent" : "FAILED", ir_label_);
    c.drawString(line, 8, 92);
    c.setTextDatum(lgfx::top_right);
    c.setTextColor(kAccent, kBg);
    std::snprintf(line, sizeof line, "%08lX", static_cast<unsigned long>(ir_code_));
    c.drawString(line, kWidth - 8, 92);
    c.setTextDatum(lgfx::top_left);
  }
  c.setTextColor(kDim, kBg);
  std::snprintf(line, sizeof line, "IR on G44, 38 kHz, %d sent", ir_sends_);
  c.drawString(line, 8, 112);
}
