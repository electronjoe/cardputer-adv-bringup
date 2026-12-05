// Host implementations of the HAL: virtual time, scripted input, fake battery.
#pragma once

#include <cstdio>
#include <deque>
#include <string>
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

// Plays scripted sine tones, timed by the virtual clock: each read returns
// the samples for the time elapsed since the previous one. The sine table is
// built by repeated rotation (no platform sin), so the samples are the same
// on every platform.
class FakeMic : public hal::Microphone {
 public:
  explicit FakeMic(const VirtualClock& clock) : clock_(clock) {
    double c = 1.0, s = 0.0;
    constexpr double kCos = 0.99998117528260111;    // cos(2*pi/1024)
    constexpr double kSin = 0.0061358846491544753;  // sin(2*pi/1024)
    for (double& v : sine_) {
      v = s;
      const double nc = c * kCos - s * kSin;
      s = s * kCos + c * kSin;
      c = nc;
    }
  }

  bool start() override {
    running = true;
    last_ms_ = clock_.millis();
    return ok;
  }
  void stop() override { running = false; }

  std::size_t read(int16_t* out, std::size_t max) override {
    if (!running) return 0;
    const uint32_t now = clock_.millis();
    const uint64_t due = static_cast<uint64_t>(now - last_ms_) * hal::kMicSampleRateHz / 1000;
    const std::size_t n = due < max ? static_cast<std::size_t>(due) : max;
    for (std::size_t i = 0; i < n; ++i) out[i] = next_sample();
    // Whole milliseconds consumed; at 16 kHz a millisecond is 16 samples.
    last_ms_ += static_cast<uint32_t>(n * 1000 / hal::kMicSampleRateHz);
    return n;
  }

  void add_tone(uint32_t hz, int amplitude) {
    tones_.push_back(
        {static_cast<uint32_t>((uint64_t{hz} << 32) / hal::kMicSampleRateHz), 0, amplitude});
  }
  void silence() { tones_.clear(); }

  bool running = false;
  bool ok = true;  // set false to simulate a mic that won't start

 private:
  struct Tone {
    uint32_t step;  // phase increment per sample (2^32 = one cycle)
    uint32_t phase;
    int amplitude;
  };

  int16_t next_sample() {
    double v = 0.0;
    for (Tone& t : tones_) {
      v += t.amplitude * sine_[t.phase >> 22];
      t.phase += t.step;
    }
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return static_cast<int16_t>(v < 0 ? v - 0.5 : v + 0.5);
  }

  const VirtualClock& clock_;
  uint32_t last_ms_ = 0;
  double sine_[1024];
  std::vector<Tone> tones_;
};

// Scripted WiFi connection and ICMP ping replies for the host simulator.
class FakeWifiPing : public hal::WifiPing {
 public:
  bool start(const char* target) override {
    ++starts;
    target_ip = target != nullptr ? target : "";
    queue_.clear();
    seq_ = 0;
    status_ = {};
    if (!ok) {
      running = false;
      status_.state = hal::WifiState::kFailed;
      std::snprintf(status_.detail, sizeof status_.detail, "init error");
      return false;
    }
    running = true;
    if (ssid.empty()) {
      status_.state = hal::WifiState::kUnconfigured;
      return true;
    }
    std::snprintf(status_.ssid, sizeof status_.ssid, "%s", ssid.c_str());
    status_.state = hal::WifiState::kConnecting;
    return true;
  }

  void stop() override {
    running = false;
    status_ = {};
    queue_.clear();
  }

  hal::WifiStatus status() const override { return status_; }

  bool poll_ping(hal::PingSample& out) override {
    if (queue_.empty()) return false;
    out = queue_.front();
    queue_.pop_front();
    return true;
  }

  void set_ssid(const std::string& s) { ssid = s; }

  void set_connected(const std::string& ip, int rssi_dbm) {
    status_.state = hal::WifiState::kConnected;
    std::snprintf(status_.ssid, sizeof status_.ssid, "%s", ssid.c_str());
    std::snprintf(status_.ip, sizeof status_.ip, "%s", ip.c_str());
    status_.rssi_dbm = rssi_dbm;
    status_.detail[0] = '\0';
  }

  void set_failed(const std::string& detail) {
    status_.state = hal::WifiState::kFailed;
    std::snprintf(status_.detail, sizeof status_.detail, "%s", detail.c_str());
  }

  void push_reply(uint32_t rtt_ms, uint8_t ttl = 116) {
    queue_.push_back({++seq_, true, rtt_ms, ttl});
  }

  void push_timeout() { queue_.push_back({++seq_, false, 0, 0}); }

  std::string ssid = "SimWiFi";
  std::string target_ip;
  bool running = false;
  bool ok = true;
  int starts = 0;

 private:
  hal::WifiStatus status_{};
  std::deque<hal::PingSample> queue_;
  uint16_t seq_ = 0;
};

}  // namespace sim
