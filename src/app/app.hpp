// Hello-world app: title, uptime, battery, and a line of typed text.
// Typing "ir" + Enter opens a Samsung TV remote screen (IR on G44);
// "mic" + Enter opens a live microphone energy spectrum; "sonar" + Enter
// opens an acoustic sonar scope (echoes against distance, and movement).
// Portable: runs unchanged on the device and in the host simulator.
#pragma once

#include <M5GFX.h>

#include <array>
#include <cstddef>
#include <string>

#include "hal/hal.hpp"
#include "sonar.hpp"
#include "spectrum.hpp"

class App {
 public:
  static constexpr int kWidth = 240;
  static constexpr int kHeight = 135;
  static constexpr std::size_t kMaxTyped = 24;
  // Longer build labels keep their tail (the hash and any -dirty suffix).
  static constexpr std::size_t kMaxBuildLabel = 16;

  // IR frames per key press: a short burst, like a real remote's tap.
  static constexpr int kIrRepeats = 2;

  // Spectrum bars fall at most this many dB per frame (they rise at once).
  static constexpr float kBarFallDb = 1.5f;

  // Sonar: frames ignored after starting while the mic warms up, and defaults.
  static constexpr int kSonarWarmupFrames = 20;
  // Defaults from the first hardware run: the speaker is ~12 dB stronger in
  // 11-16 kHz, and 50% volume with +24 dB mic gain reads ~30% input.
  static constexpr int kSonarDefaultVolume = 50;  // % of full scale
  static constexpr int kSonarDefaultGain = 8;     // 3 dB steps
  static constexpr int kSonarDefaultBand = 1;     // sonar::kBands index

  App(hal::Clock& clock, hal::Keyboard& keyboard, hal::Power& power, hal::IrTransmitter& ir,
      hal::Microphone& mic, hal::AudioDuplex& duplex);

  // Drain input and advance state. Call once per frame.
  void update();

  // Draw the whole screen into a kWidth x kHeight canvas.
  void render(lgfx::LGFX_Sprite& canvas) const;

  // Firmware version and image hash, drawn top-right so you can tell what is
  // running. The device passes esp_app_get_description()->version and the
  // first hex digits of esp_app_get_elf_sha256(); empty strings draw nothing.
  void set_build_info(std::string version, std::string image_hash);

  const std::string& typed() const { return typed_; }
  const std::string& build_version() const { return build_version_; }
  const std::string& build_hash() const { return build_hash_; }
  bool shift_held() const { return shift_held_; }
  bool ir_mode() const { return ir_mode_; }
  int ir_sends() const { return ir_sends_; }
  bool mic_mode() const { return mic_mode_; }
  const spectrum::Analyzer& analyzer() const { return analyzer_; }
  bool sonar_mode() const { return sonar_mode_; }
  const sonar::Sonar& sonar() const { return sonar_; }
  const sonar::MotionDetector& sonar_motion() const { return sonar_motion_; }
  int sonar_volume() const { return sonar_volume_; }
  int sonar_gain() const { return sonar_gain_; }
  // The last received sonar frame (sonar::kFrame samples).
  const int16_t* sonar_rx() const { return sonar_rx_.data(); }
  // True once after "d" is pressed on the sonar screen: the firmware then
  // prints sonar_rx() over USB for offline analysis.
  bool take_sonar_dump() {
    const bool d = sonar_dump_;
    sonar_dump_ = false;
    return d;
  }

 private:
  void on_key(const hal::KeyEvent& ev);
  void on_ir_key(char base);
  void render_ir(lgfx::LGFX_Sprite& canvas) const;
  void open_mic();
  void update_mic();
  void render_mic(lgfx::LGFX_Sprite& canvas) const;
  void open_sonar();
  void on_sonar_key(char base);
  void update_sonar();
  void render_sonar(lgfx::LGFX_Sprite& canvas) const;

  hal::Clock& clock_;
  hal::Keyboard& keyboard_;
  hal::Power& power_;
  hal::IrTransmitter& ir_;
  hal::Microphone& mic_;
  hal::AudioDuplex& duplex_;
  std::string typed_;
  bool shift_held_ = false;
  std::string build_version_;
  std::string build_hash_;

  bool ir_mode_ = false;
  int ir_sends_ = 0;
  bool ir_ok_ = true;
  const char* ir_label_ = nullptr;  // last button sent; nullptr = none yet
  uint32_t ir_code_ = 0;

  bool mic_mode_ = false;
  bool mic_ok_ = true;
  spectrum::Analyzer analyzer_;
  std::array<float, spectrum::kBands> bars_db_{};  // displayed, with fall-off

  bool sonar_mode_ = false;
  bool sonar_ok_ = true;
  bool sonar_tx_dirty_ = true;
  int sonar_warmup_ = 0;
  int sonar_volume_ = kSonarDefaultVolume;
  int sonar_gain_ = kSonarDefaultGain;
  bool sonar_dump_ = false;
  sonar::Sonar sonar_;
  sonar::MotionDetector sonar_motion_{0.05f};
  std::array<int16_t, sonar::kFrame> sonar_tx_{};
  std::array<int16_t, sonar::kFrame> sonar_rx_{};
};
