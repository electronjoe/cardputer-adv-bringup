// Host implementations of the HAL: virtual time, scripted input, fake battery.
#pragma once

#include <deque>

#include "hal/hal.hpp"

namespace sim {

class VirtualClock : public hal::Clock {
 public:
  uint32_t millis() const override { return now_; }
  void advance(uint32_t ms) { now_ += ms; }

 private:
  uint32_t now_ = 0;
};

class ScriptedKeyboard : public hal::Keyboard {
 public:
  void push(const hal::KeyEvent& ev) { queue_.push_back(ev); }
  bool poll(hal::KeyEvent& out) override {
    if (queue_.empty()) return false;
    out = queue_.front();
    queue_.pop_front();
    return true;
  }

 private:
  std::deque<hal::KeyEvent> queue_;
};

class FakePower : public hal::Power {
 public:
  int battery_percent() const override { return percent_; }
  void set(int percent) { percent_ = percent; }

 private:
  int percent_ = 100;
};

}  // namespace sim
