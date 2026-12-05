// Host implementations of the HAL: virtual time, scripted input, fake battery.
#pragma once

#include <deque>
#include <vector>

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

// Records what the app sent instead of blinking an LED.
class FakeIr : public hal::IrTransmitter {
 public:
  bool send(const hal::IrPulse* pulses, std::size_t count, uint32_t carrier_hz,
            int repeats) override {
    last.assign(pulses, pulses + count);
    last_carrier_hz = carrier_hz;
    last_repeats = repeats;
    ++sends;
    return ok;
  }

  std::vector<hal::IrPulse> last;
  uint32_t last_carrier_hz = 0;
  int last_repeats = 0;
  int sends = 0;
  bool ok = true;  // set false to simulate a failed send
};

}  // namespace sim
