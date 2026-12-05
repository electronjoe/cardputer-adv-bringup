// Hardware abstraction layer: the only way app code reaches the outside world.
//
// Rules (enforced by scripts/check-boundaries.sh):
//  - src/app may include this header and <M5GFX.h> (for drawing into a canvas),
//    and nothing platform-specific: no esp_*, freertos, driver/, Arduino, M5Unified.
//  - Time and input come only through these interfaces, never from millis(),
//    esp_timer or rand(). That keeps the host simulator deterministic.
#pragma once

#include <cstddef>
#include <cstdint>

namespace hal {

class Clock {
 public:
  virtual ~Clock() = default;
  // Milliseconds since boot. Virtual time in the simulator.
  virtual uint32_t millis() const = 0;
};

// A key on the physical 4x14 grid, in logical layout coordinates
// (row 0 = number row, col 0 = leftmost). See src/app/keymap.hpp.
struct KeyEvent {
  uint8_t row;
  uint8_t col;
  bool pressed;  // false = released
};

class Keyboard {
 public:
  virtual ~Keyboard() = default;
  // Returns true and fills `out` while events are queued.
  virtual bool poll(KeyEvent& out) = 0;
};

class Power {
 public:
  virtual ~Power() = default;
  // 0..100, or -1 if unknown.
  virtual int battery_percent() const = 0;
};

// One burst of carrier (mark) followed by silence (space), in microseconds.
struct IrPulse {
  uint16_t mark_us;
  uint16_t space_us;
};

class IrTransmitter {
 public:
  virtual ~IrTransmitter() = default;
  // Send `count` pulses on a carrier of `carrier_hz`, `repeats` times back to
  // back. Blocks until sent. Returns false if the transmitter failed.
  virtual bool send(const IrPulse* pulses, std::size_t count, uint32_t carrier_hz, int repeats) = 0;
};

// Mono 16-bit audio at kMicSampleRateHz.
constexpr uint32_t kMicSampleRateHz = 16000;

class Microphone {
 public:
  virtual ~Microphone() = default;
  // Start or stop capturing. start() returns false if the mic can't start.
  virtual bool start() = 0;
  virtual void stop() = 0;
  // Copy up to `max` captured samples, oldest first, without blocking.
  // Returns how many were copied (0 when none are ready).
  virtual std::size_t read(int16_t* out, std::size_t max) = 0;
};

}  // namespace hal
