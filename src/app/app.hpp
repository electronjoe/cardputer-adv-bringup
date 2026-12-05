// Hello-world app: title, uptime, battery, and a line of typed text.
// Typing "ir" + Enter opens a Samsung TV remote screen (IR on G44);
// "mic" + Enter opens a live microphone energy spectrum; "sonar" + Enter
// opens an acoustic sonar scope (echoes against distance, and movement);
// "alarm" + Enter arms a sonar motion alarm; "ping" + Enter joins WiFi and
// runs live ICMP ping statistics to 8.8.8.8.
// Portable: runs unchanged on the device and in the host simulator.
#pragma once

#include <M5GFX.h>

#include <array>
#include <cstddef>
#include <string>

#include "hal/hal.hpp"
#include "ping_stats.hpp"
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
  static constexpr int kSonarDefaultVolume = 80;  // % of full scale
  static constexpr int kSonarDefaultGain = 8;     // 3 dB steps
  static constexpr int kSonarDefaultBand = 1;     // sonar::kBands index
  // The sonar plot marks the nearest window whose score is above this. The
  // sonar screen's baseline also stops adapting while the score is above it,
  // so it doesn't learn a moving hand as part of the room.
  static constexpr float kSonarMarkAbove = 3.0f;
  // Sonar screen views, cycled with "v": the echo profile, and waterfalls of
  // change against the still room or against the previous ping.
  enum class SonarView { kProfile, kRoom, kPing };

  // Alarm: it sounds when the motion score stays above the sensitivity's
  // threshold for kAlarmTriggerFrames pings (150 ms), then plays a siren for
  // kAlarmSirenFrames, stays silent for kAlarmCooldownFrames while the room
  // quietens, and calibrates again.
  static constexpr int kAlarmTriggerFrames = 3;
  static constexpr int kAlarmSirenFrames = 60;     // 3 s
  static constexpr int kAlarmCooldownFrames = 10;  // 0.5 s
  static constexpr int kAlarmDefaultSensitivity = 8;
  // Score threshold for sensitivity 1 (least) .. 9 (most sensitive).
  static float alarm_threshold(int sensitivity);
  enum class AlarmState { kCalibrating, kArmed, kSiren, kCooldown };

  static constexpr const char* kPingTarget = "8.8.8.8";

  App(hal::Clock& clock, hal::Keyboard& keyboard, hal::Power& power, hal::IrTransmitter& ir,
      hal::Microphone& mic, hal::AudioDuplex& duplex, hal::WifiPing& wifi);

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
  // Fed every ping's own CIR (no averaging): drives the waterfalls.
  const sonar::MotionDetector& sonar_live() const { return sonar_live_; }
  SonarView sonar_view() const { return sonar_view_; }
  const sonar::Waterfall& sonar_waterfall(sonar::ChangeKind kind) const {
    return kind == sonar::ChangeKind::kRoom ? fall_room_ : fall_ping_;
  }
  // "r" on the sonar screen: the firmware streams every received frame over
  // USB while this is on (scripts/sonar_record.py saves them).
  bool sonar_recording() const { return sonar_recording_; }
  // Frames received on the sonar screen since it opened: changes whenever
  // sonar_rx() holds a new frame.
  uint32_t sonar_frames() const { return sonar_frames_; }
  bool alarm_mode() const { return alarm_mode_; }
  AlarmState alarm_state() const { return alarm_state_; }
  int alarm_sensitivity() const { return alarm_sensitivity_; }
  int alarm_count() const { return alarm_count_; }
  float alarm_last_m() const { return alarm_last_m_; }
  const sonar::MotionDetector& alarm_motion() const { return alarm_motion_; }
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
  bool ping_mode() const { return ping_mode_; }
  const hal::WifiStatus& wifi_status() const { return wifi_status_; }
  const ping_stats::PingStats& ping_stats() const { return ping_stats_; }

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
  // Shared by sonar and alarm: start the duplex audio, play chirps / siren /
  // silence, and turn a received frame into an averaged CIR.
  bool start_sonar_audio();
  void play_chirps();
  void play_siren();
  void play_silence();
  bool sonar_ingest();  // true when sonar_avg_ holds a fresh, full average
  void relearn_sonar();
  void open_alarm();
  void on_alarm_key(char base);
  void update_alarm();
  void enter_alarm_calibration();
  void render_alarm(lgfx::LGFX_Sprite& canvas) const;
  void open_ping();
  void on_ping_key(char base);
  void update_ping();
  void render_ping(lgfx::LGFX_Sprite& canvas) const;

  hal::Clock& clock_;
  hal::Keyboard& keyboard_;
  hal::Power& power_;
  hal::IrTransmitter& ir_;
  hal::Microphone& mic_;
  hal::AudioDuplex& duplex_;
  hal::WifiPing& wifi_;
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
  sonar::MotionDetector sonar_motion_{0.05f, kSonarMarkAbove};
  sonar::MotionDetector sonar_live_{0.05f, kSonarMarkAbove};
  int sonar_live_lag_ = -1;  // lag sonar_live_ learned the room at
  SonarView sonar_view_ = SonarView::kProfile;
  sonar::Waterfall fall_room_;
  sonar::Waterfall fall_ping_;
  bool sonar_recording_ = false;
  uint32_t sonar_frames_ = 0;
  sonar::CirAverager sonar_avg_;
  int sonar_avg_lag_ = -1;                             // lag the average was built at
  std::array<int16_t, 4 * sonar::kFrame> sonar_tx_{};  // up to 4 frames (siren)
  std::array<int16_t, sonar::kFrame> sonar_rx_{};

  bool alarm_mode_ = false;
  AlarmState alarm_state_ = AlarmState::kCalibrating;
  int alarm_sensitivity_ = kAlarmDefaultSensitivity;
  int alarm_hits_ = 0;    // consecutive pings above the threshold
  int alarm_frames_ = 0;  // pings spent in the current siren / cooldown
  int alarm_count_ = 0;
  float alarm_last_m_ = -1.0f;
  // Adapts (slow creep is absorbed) only while the score is under threshold.
  sonar::MotionDetector alarm_motion_{0.1f};

  bool ping_mode_ = false;
  bool wifi_ok_ = true;
  uint32_t ping_start_ms_ = 0;
  hal::WifiStatus wifi_status_{};
  ping_stats::PingStats ping_stats_;
};
