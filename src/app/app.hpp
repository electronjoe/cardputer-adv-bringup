// Hello-world app: title, uptime, battery, and a line of typed text.
// Portable: runs unchanged on the device and in the host simulator.
#pragma once

#include <M5GFX.h>

#include <cstddef>
#include <string>

#include "hal/hal.hpp"

class App {
 public:
  static constexpr int kWidth = 240;
  static constexpr int kHeight = 135;
  static constexpr std::size_t kMaxTyped = 24;

  App(hal::Clock& clock, hal::Keyboard& keyboard, hal::Power& power);

  // Drain input and advance state. Call once per frame.
  void update();

  // Draw the whole screen into a kWidth x kHeight canvas.
  void render(lgfx::LGFX_Sprite& canvas) const;

  const std::string& typed() const { return typed_; }
  bool shift_held() const { return shift_held_; }

 private:
  void on_key(const hal::KeyEvent& ev);

  hal::Clock& clock_;
  hal::Keyboard& keyboard_;
  hal::Power& power_;
  std::string typed_;
  bool shift_held_ = false;
};
