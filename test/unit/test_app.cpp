#include "app/app.hpp"
#include "app/keymap.hpp"
#include "check.hpp"
#include "drivers/samsung_ir.hpp"
#include "sim/fake_duplex.hpp"
#include "sim/sim_hal.hpp"

namespace {

struct Fixture {
  sim::VirtualClock clock;
  sim::ScriptedKeyboard keyboard;
  sim::FakePower power;
  sim::FakeIr ir;
  sim::FakeMic mic{clock};
  sim::FakeDuplex duplex;
  sim::FakeWifiPing wifi;
  App app{clock, keyboard, power, ir, mic, duplex, wifi};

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

namespace {

void type(Fixture& f, const char* text) {
  for (const char* p = text; *p; ++p) f.tap(*p);
}

uint32_t last_ir_word(const Fixture& f) {
  uint32_t word = 0;
  CHECK(samsung_ir::decode_word(f.ir.last.data(), f.ir.last.size(), word));
  return word;
}

}  // namespace

TEST(ir_and_enter_opens_the_tv_remote) {
  Fixture f;
  type(f, "ir");
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK(f.app.ir_mode());
  CHECK_EQ(f.app.typed(), std::string(""));

  f.tap(keymap::kBackspace);  // del leaves the remote
  f.app.update();
  CHECK(!f.app.ir_mode());
}

TEST(other_text_and_enter_stays_on_the_typing_screen) {
  Fixture f;
  type(f, "irx");
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK(!f.app.ir_mode());
}

TEST(remote_keys_send_samsung_codes) {
  Fixture f;
  type(f, "ir");
  f.tap(keymap::kEnter);
  f.tap('1');
  f.app.update();
  CHECK_EQ(f.ir.sends, 1);
  CHECK_EQ(f.ir.last_carrier_hz, samsung_ir::kCarrierHz);
  CHECK_EQ(f.ir.last_repeats, App::kIrRepeats);
  CHECK_EQ(last_ir_word(f), 0xE0E09966u);  // power on

  f.tap('0');
  f.app.update();
  CHECK_EQ(last_ir_word(f), 0xE0E019E6u);  // power off

  f.tap('p');
  f.app.update();
  CHECK_EQ(last_ir_word(f), 0xE0E040BFu);  // power toggle

  f.tap('x');  // not a remote key: nothing sent, nothing typed
  f.app.update();
  CHECK_EQ(f.ir.sends, 3);
  CHECK_EQ(f.app.ir_sends(), 3);
  CHECK_EQ(f.app.typed(), std::string(""));
}

TEST(shifted_remote_key_sends_the_same_code) {
  Fixture f;
  type(f, "ir");
  f.tap(keymap::kEnter);
  f.press(keymap::kShift, true);
  f.tap('=');  // the "+" key
  f.press(keymap::kShift, false);
  f.app.update();
  CHECK_EQ(f.ir.sends, 1);
  CHECK_EQ(last_ir_word(f), 0xE0E0E01Fu);  // volume up
}

TEST(mic_and_enter_opens_the_spectrum_and_del_closes_it) {
  Fixture f;
  type(f, "mic");
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK(f.app.mic_mode());
  CHECK(f.mic.running);

  f.tap(keymap::kBackspace);
  f.app.update();
  CHECK(!f.app.mic_mode());
  CHECK(!f.mic.running);
}

TEST(spectrum_follows_the_mic) {
  Fixture f;
  f.mic.add_tone(2000, 8000);
  type(f, "mic");
  f.tap(keymap::kEnter);
  f.app.update();
  for (int i = 0; i < 20; ++i) {
    f.clock.advance(16);
    f.app.update();
  }
  CHECK_EQ(f.app.analyzer().peak_hz(), 2000u);

  f.mic.silence();
  for (int i = 0; i < 20; ++i) {
    f.clock.advance(16);
    f.app.update();
  }
  CHECK_EQ(f.app.analyzer().peak_hz(), 0u);
}

TEST(sonar_opens_measures_and_closes) {
  Fixture f;
  type(f, "sonar");
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK(f.app.sonar_mode());
  CHECK(f.duplex.running);
  for (int i = 0; i < App::kSonarWarmupFrames + 3 * sonar::MotionDetector::kCalibrationFrames + 2;
       ++i)
    f.app.update();
  CHECK(f.app.sonar().locked());
  CHECK(f.app.sonar_motion().calibrated());

  f.tap('=');
  f.tap(']');
  f.tap(']');
  f.app.update();
  CHECK_EQ(f.app.sonar_volume(), App::kSonarDefaultVolume + 10);
  CHECK_EQ(f.duplex.gain_step, App::kSonarDefaultGain + 2);
  CHECK(!f.app.sonar_motion().calibrated());  // settings changed: relearn the room

  f.tap(keymap::kBackspace);
  f.app.update();
  CHECK(!f.app.sonar_mode());
  CHECK(!f.duplex.running);
}

TEST(sonar_views_recording_and_relearn_keys) {
  Fixture f;
  type(f, "sonar");
  f.tap(keymap::kEnter);
  const int ready = App::kSonarWarmupFrames + 2 * 3 * sonar::MotionDetector::kCalibrationFrames + 5;
  for (int i = 0; i < ready; ++i) f.app.update();
  CHECK(f.app.sonar_live().calibrated());
  CHECK(f.app.sonar_waterfall(sonar::ChangeKind::kRoom).rows() > 0);
  CHECK(f.app.sonar_waterfall(sonar::ChangeKind::kPing).rows() > 0);
  CHECK(f.app.sonar_frames() >= static_cast<uint32_t>(ready));

  CHECK(f.app.sonar_view() == App::SonarView::kProfile);
  f.tap('v');
  f.app.update();
  CHECK(f.app.sonar_view() == App::SonarView::kRoom);
  f.tap('v');
  f.tap('v');
  f.app.update();
  CHECK(f.app.sonar_view() == App::SonarView::kProfile);
  CHECK(f.app.sonar_live().calibrated());  // changing the view keeps what was learned

  CHECK(!f.app.sonar_recording());
  f.tap('r');
  f.app.update();
  CHECK(f.app.sonar_recording());
  CHECK(f.app.sonar_live().calibrated());

  f.tap('c');
  f.app.update();
  CHECK(!f.app.sonar_live().calibrated());
  CHECK(!f.app.sonar_motion().calibrated());
  CHECK_EQ(f.app.sonar_waterfall(sonar::ChangeKind::kRoom).rows(), 0);
  CHECK(f.app.sonar_recording());  // relearning doesn't stop a recording

  f.tap(keymap::kBackspace);
  f.app.update();
  CHECK(!f.app.sonar_recording());
}

namespace {

// Advance until the alarm reaches `state` (or give up after `limit` pings).
bool run_until(Fixture& f, App::AlarmState state, int limit = 400) {
  for (int i = 0; i < limit; ++i) {
    if (f.app.alarm_state() == state) return true;
    f.app.update();
  }
  return f.app.alarm_state() == state;
}

}  // namespace

TEST(alarm_arms_triggers_on_a_twitch_and_rearms) {
  Fixture f;
  type(f, "alarm");
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK(f.app.alarm_mode());
  CHECK(f.app.alarm_state() == App::AlarmState::kCalibrating);
  CHECK(run_until(f, App::AlarmState::kArmed));

  // A still room stays armed.
  for (int i = 0; i < 200; ++i) f.app.update();
  CHECK(f.app.alarm_state() == App::AlarmState::kArmed);
  CHECK_EQ(f.app.alarm_count(), 0);

  // The person at 1.5 m twitches by 3 mm.
  f.duplex.set_person_mm(1503);
  CHECK(run_until(f, App::AlarmState::kSiren, 10));
  CHECK_EQ(f.app.alarm_count(), 1);
  CHECK(f.app.alarm_last_m() > 1.40f && f.app.alarm_last_m() < 1.55f);

  // Siren, cooldown, then it learns the room again and re-arms.
  CHECK(run_until(f, App::AlarmState::kCooldown, App::kAlarmSirenFrames + 1));
  CHECK(run_until(f, App::AlarmState::kCalibrating, App::kAlarmCooldownFrames + 1));
  CHECK(run_until(f, App::AlarmState::kArmed));
  CHECK_EQ(f.app.alarm_count(), 1);

  f.tap(keymap::kBackspace);
  f.app.update();
  CHECK(!f.app.alarm_mode());
  CHECK(!f.duplex.running);
}

TEST(alarm_sensitivity_keys) {
  Fixture f;
  type(f, "alarm");
  f.tap(keymap::kEnter);
  f.tap('3');
  f.app.update();
  CHECK_EQ(f.app.alarm_sensitivity(), 3);
  CHECK(App::alarm_threshold(9) < App::alarm_threshold(1));
  for (int s = 2; s <= 9; ++s) CHECK(App::alarm_threshold(s) < App::alarm_threshold(s - 1));
}

TEST(alarm_reports_the_nearest_change_not_the_strongest) {
  Fixture f;
  type(f, "alarm");
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK(run_until(f, App::AlarmState::kArmed));
  // A small twitch near (desk at 0.40 m is fixed; the person moves from 1.5
  // to 0.6 m: the change at 0.6 m comes first, the vacated 1.5 m echo later).
  f.duplex.set_person_mm(600);
  CHECK(run_until(f, App::AlarmState::kSiren, 10));
  CHECK(f.app.alarm_last_m() > 0.50f && f.app.alarm_last_m() < 0.65f);
}

TEST(ping_command_opens_joins_collects_stats_and_closes) {
  Fixture f;
  f.wifi.set_ssid("TestNet");
  type(f, "ping");
  f.tap(keymap::kEnter);
  f.app.update();
  CHECK(f.app.ping_mode());
  CHECK(f.wifi.running);
  CHECK_EQ(f.wifi.target_ip, std::string("8.8.8.8"));
  CHECK(f.app.wifi_status().state == hal::WifiState::kConnecting);

  f.wifi.set_connected("10.0.0.42", -58);
  f.wifi.push_reply(22, 116);
  f.wifi.push_reply(30, 116);
  f.wifi.push_timeout();
  f.app.update();
  CHECK(f.app.wifi_status().state == hal::WifiState::kConnected);
  CHECK_EQ(f.app.ping_stats().sent(), 3u);
  CHECK_EQ(f.app.ping_stats().received(), 2u);
  CHECK_EQ(f.app.ping_stats().lost(), 1u);

  // "r" while connected resets stats without restarting WiFi.
  const int starts_before = f.wifi.starts;
  f.tap('r');
  f.app.update();
  CHECK_EQ(f.app.ping_stats().sent(), 0u);
  CHECK_EQ(f.wifi.starts, starts_before);

  // "r" after a failure retries WiFi.
  f.wifi.set_failed("no AP");
  f.app.update();
  CHECK(f.app.wifi_status().state == hal::WifiState::kFailed);
  f.tap('r');
  f.app.update();
  CHECK_EQ(f.wifi.starts, starts_before + 1);
  CHECK(f.app.wifi_status().state == hal::WifiState::kConnecting);

  f.tap(keymap::kBackspace);
  f.app.update();
  CHECK(!f.app.ping_mode());
  CHECK(!f.wifi.running);
}
