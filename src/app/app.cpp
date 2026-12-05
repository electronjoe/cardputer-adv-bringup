#include "app.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "drivers/samsung_ir.hpp"
#include "keymap.hpp"

App::App(hal::Clock& clock, hal::Keyboard& keyboard, hal::Power& power, hal::IrTransmitter& ir,
         hal::Microphone& mic, hal::AudioDuplex& duplex, hal::WifiPing& wifi)
    : clock_(clock),
      keyboard_(keyboard),
      power_(power),
      ir_(ir),
      mic_(mic),
      duplex_(duplex),
      wifi_(wifi) {
  bars_db_.fill(spectrum::kFloorDb);
  sonar_.set_band(kSonarDefaultBand);
}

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
  if (mic_mode_) update_mic();
  if (sonar_mode_) update_sonar();
  if (alarm_mode_) update_alarm();
  if (ping_mode_) update_ping();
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
  if (sonar_mode_) {
    on_sonar_key(base);
    return;
  }
  if (alarm_mode_) {
    on_alarm_key(base);
    return;
  }
  if (ping_mode_) {
    on_ping_key(base);
    return;
  }
  if (mic_mode_) {
    if (base == keymap::kBackspace) {
      mic_.stop();
      mic_mode_ = false;
    }
    return;
  }

  const char ch = keymap::translate(ev.row, ev.col, shift_held_);
  if (ch == keymap::kBackspace) {
    if (!typed_.empty()) typed_.pop_back();
  } else if (ch == keymap::kEnter) {
    if (typed_ == "ir" || typed_ == "IR") ir_mode_ = true;
    if (typed_ == "mic" || typed_ == "MIC") open_mic();
    if (typed_ == "sonar" || typed_ == "SONAR") open_sonar();
    if (typed_ == "alarm" || typed_ == "ALARM") open_alarm();
    if (typed_ == "ping" || typed_ == "PING") open_ping();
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
  if (mic_mode_) {
    render_mic(c);
    return;
  }
  if (sonar_mode_) {
    render_sonar(c);
    return;
  }
  if (alarm_mode_) {
    render_alarm(c);
    return;
  }
  if (ping_mode_) {
    render_ping(c);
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
  c.drawString(shift_held_ ? "SHIFT" : "ir, mic, sonar, alarm, ping", 8, 114);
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

void App::open_mic() {
  mic_mode_ = true;
  analyzer_.clear();
  bars_db_.fill(spectrum::kFloorDb);
  mic_ok_ = mic_.start();
}

void App::update_mic() {
  int16_t chunk[spectrum::kFftSize];
  bool fresh = false;
  for (int guard = 0; guard < 16; ++guard) {
    const std::size_t n = mic_.read(chunk, spectrum::kFftSize);
    if (n == 0) break;
    analyzer_.push(chunk, n);
    fresh = true;
  }
  if (!fresh) return;
  analyzer_.compute();
  for (int b = 0; b < spectrum::kBands; ++b) {
    float& shown = bars_db_[static_cast<std::size_t>(b)];
    const float now = analyzer_.band_db(b);
    shown = now > shown - kBarFallDb ? now : shown - kBarFallDb;
  }
}

void App::render_mic(lgfx::LGFX_Sprite& c) const {
  // Bars span kBottomDb..kTopDb dBFS over kBarsTop..kBarsBottom.
  constexpr float kTopDb = -10.0f;
  constexpr float kBottomDb = -90.0f;
  constexpr int kBarsTop = 32;
  constexpr int kBarsBottom = 110;
  constexpr int kBarPitch = 8;
  constexpr int kBarsLeft = (kWidth - spectrum::kBands * kBarPitch) / 2;

  c.setTextDatum(lgfx::top_left);
  c.setFont(&fonts::FreeSansBold9pt7b);
  c.setTextColor(TFT_WHITE, kBg);
  c.drawString("Mic spectrum", 8, 8);

  char line[48];
  c.setFont(&fonts::Font2);
  c.setTextDatum(lgfx::top_right);
  const uint32_t hz = analyzer_.peak_hz();
  if (!mic_ok_) {
    c.setTextColor(kError, kBg);
    c.drawString("mic FAILED", kWidth - 8, 10);
  } else if (hz == 0) {
    c.setTextColor(kDim, kBg);
    c.drawString("quiet", kWidth - 8, 10);
  } else {
    c.setTextColor(kAccent, kBg);
    if (hz >= 1000) {
      std::snprintf(line, sizeof line, "peak %lu.%lu kHz", static_cast<unsigned long>(hz / 1000),
                    static_cast<unsigned long>((hz % 1000) / 100));
    } else {
      std::snprintf(line, sizeof line, "peak %lu Hz", static_cast<unsigned long>(hz));
    }
    c.drawString(line, kWidth - 8, 10);
  }

  // Faint guide lines every 20 dB.
  for (int db = -30; db >= -70; db -= 20) {
    const int y = kBarsBottom - static_cast<int>((static_cast<float>(db) - kBottomDb) /
                                                 (kTopDb - kBottomDb) * (kBarsBottom - kBarsTop));
    c.drawFastHLine(kBarsLeft, y, spectrum::kBands * kBarPitch, 0x2104);
  }
  for (int b = 0; b < spectrum::kBands; ++b) {
    float db = bars_db_[static_cast<std::size_t>(b)];
    if (db > kTopDb) db = kTopDb;
    const int h =
        db <= kBottomDb
            ? 0
            : static_cast<int>((db - kBottomDb) / (kTopDb - kBottomDb) * (kBarsBottom - kBarsTop));
    if (h > 0) {
      c.fillRect(kBarsLeft + b * kBarPitch + 1, kBarsBottom - h, kBarPitch - 2, h, kAccent);
    }
  }
  c.drawFastHLine(kBarsLeft, kBarsBottom, spectrum::kBands * kBarPitch, kDim);

  // Frequency labels under the band that holds each frequency.
  c.setFont(&fonts::Font0);
  c.setTextColor(kDim, kBg);
  c.setTextDatum(lgfx::top_center);
  struct Label {
    uint32_t hz;
    const char* text;
  };
  for (const Label& l : {Label{125, "125"}, Label{500, "500"}, Label{1000, "1k"}, Label{2000, "2k"},
                         Label{4000, "4k"}, Label{7500, "8k"}}) {
    const int b = spectrum::band_of_hz(l.hz);
    if (b >= 0) c.drawString(l.text, kBarsLeft + b * kBarPitch + kBarPitch / 2, kBarsBottom + 3);
  }

  c.setTextDatum(lgfx::top_left);
  const float level = analyzer_.level_db();
  if (level <= spectrum::kFloorDb) {
    std::snprintf(line, sizeof line, "level -- dBFS");
  } else {
    std::snprintf(line, sizeof line, "level %d dBFS", static_cast<int>(level - 0.5f));
  }
  c.drawString(line, 8, 123);
  c.setTextDatum(lgfx::top_right);
  c.drawString("del: back", kWidth - 8, 123);
}

bool App::start_sonar_audio() {
  sonar_warmup_ = kSonarWarmupFrames;
  sonar_.unlock();
  sonar_avg_.reset();
  sonar_avg_lag_ = -1;
  sonar_ok_ = duplex_.start();
  duplex_.set_mic_gain(sonar_gain_);
  if (sonar_ok_) play_chirps();
  return sonar_ok_;
}

void App::play_chirps() {
  sonar_.fill_tx(static_cast<float>(sonar_volume_) / 100.0f, sonar_tx_.data());
  if (!duplex_.set_tx_loop(sonar_tx_.data(), sonar::kFrame)) sonar_ok_ = false;
  sonar_tx_dirty_ = false;
}

void App::play_siren() {
  // 880 Hz then 1320 Hz, 100 ms each: whole cycles in each half, so the
  // 200 ms loop repeats without a click.
  constexpr int kHalf = 2 * sonar::kFrame;
  for (int n = 0; n < 2 * kHalf; ++n) {
    const double hz = n < kHalf ? 880.0 : 1320.0;
    const double v = 0.8 * 32767.0 * sonar::sin_turns(hz * n / sonar::kSampleRateHz);
    sonar_tx_[static_cast<std::size_t>(n)] = static_cast<int16_t>(v < 0 ? v - 0.5 : v + 0.5);
  }
  if (!duplex_.set_tx_loop(sonar_tx_.data(), 4 * sonar::kFrame)) sonar_ok_ = false;
}

void App::play_silence() {
  std::fill(sonar_tx_.begin(), sonar_tx_.begin() + sonar::kFrame, int16_t{0});
  if (!duplex_.set_tx_loop(sonar_tx_.data(), sonar::kFrame)) sonar_ok_ = false;
}

bool App::sonar_ingest() {
  if (sonar_warmup_ > 0) {
    --sonar_warmup_;
    return false;
  }
  sonar_.process(sonar_rx_.data());
  if (sonar_.lag() != sonar_avg_lag_) {  // the lock moved: old CIRs don't line up
    sonar_avg_.reset();
    sonar_avg_lag_ = sonar_.lag();
  }
  sonar_avg_.add(sonar_.cir());
  return sonar_avg_.full();
}

void App::open_sonar() {
  sonar_mode_ = true;
  sonar_frames_ = 0;
  sonar_recording_ = false;
  relearn_sonar();
  start_sonar_audio();
}

void App::relearn_sonar() {
  sonar_motion_.reset();
  sonar_live_.reset();
  sonar_live_lag_ = -1;
  fall_room_.clear();
  fall_ping_.clear();
  sonar_avg_.reset();
}

void App::on_sonar_key(char base) {
  switch (base) {
    case keymap::kBackspace:
      duplex_.stop();
      sonar_mode_ = false;
      sonar_recording_ = false;
      return;
    case '=':
      if (sonar_volume_ < 100) sonar_volume_ += 10;
      sonar_tx_dirty_ = true;
      break;
    case '-':
      if (sonar_volume_ > 10) sonar_volume_ -= 10;
      sonar_tx_dirty_ = true;
      break;
    case ']':
      if (sonar_gain_ < 10) duplex_.set_mic_gain(++sonar_gain_);
      break;
    case '[':
      if (sonar_gain_ > 0) duplex_.set_mic_gain(--sonar_gain_);
      break;
    case 'b':
      sonar_.set_band((sonar_.band() + 1) % static_cast<int>(sonar::kBands.size()));
      sonar_tx_dirty_ = true;
      break;
    case 'c':  // relearn the room (the baseline no longer adapts while things move)
      break;
    case 'v':
      sonar_view_ = sonar_view_ == SonarView::kProfile ? SonarView::kRoom
                    : sonar_view_ == SonarView::kRoom  ? SonarView::kPing
                                                       : SonarView::kProfile;
      return;
    case 'r':
      sonar_recording_ = !sonar_recording_;
      return;
    case 'd':
      sonar_dump_ = true;
      return;
    default:
      return;
  }
  relearn_sonar();  // the echoes changed: learn the room again
}

void App::update_sonar() {
  if (!sonar_ok_) return;
  if (sonar_tx_dirty_) play_chirps();
  if (!duplex_.read_frame(sonar_rx_.data(), sonar_rx_.size())) return;
  ++sonar_frames_;
  const bool processed = sonar_warmup_ == 0;  // sonar_ingest() runs the sonar on it
  if (sonar_ingest()) sonar_motion_.update(sonar_avg_.mean());
  if (!processed || !sonar_.locked()) return;
  if (sonar_.lag() != sonar_live_lag_) {  // the lock moved: the learned room is off by that
    sonar_live_.reset();
    sonar_live_lag_ = sonar_.lag();
  }
  sonar_live_.update(sonar_.cir());
  if (!sonar_live_.calibrated()) return;
  std::array<uint8_t, sonar::Waterfall::kCols> row{};
  sonar::change_row(sonar_live_, sonar::ChangeKind::kRoom, sonar::Waterfall::kCols, row.data());
  fall_room_.push(row.data());
  sonar::change_row(sonar_live_, sonar::ChangeKind::kPing, sonar::Waterfall::kCols, row.data());
  fall_ping_.push(row.data());
}

namespace {

// Waterfall colours by change level (sonar::change_row): dark red through
// orange and yellow to white, 3 dB a step. Level 0 is not drawn.
constexpr uint16_t rgb565(int r, int g, int b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
constexpr uint16_t change_color(int level) {
  struct Stop {
    int level, r, g, b;
  };
  constexpr Stop kStops[] = {
      {1, 90, 20, 0}, {4, 210, 80, 0}, {7, 255, 180, 0}, {10, 255, 255, 255}};
  for (int i = 0; i + 1 < 4; ++i) {
    const Stop& lo = kStops[i];
    const Stop& hi = kStops[i + 1];
    if (level <= hi.level) {
      const int t = level - lo.level, n = hi.level - lo.level;
      return rgb565(lo.r + (hi.r - lo.r) * t / n, lo.g + (hi.g - lo.g) * t / n,
                    lo.b + (hi.b - lo.b) * t / n);
    }
  }
  return rgb565(255, 255, 255);
}

}  // namespace

void App::render_sonar(lgfx::LGFX_Sprite& c) const {
  // Plot: distance 0..kRangeBins across kPlotW px. Profile: height = dB below
  // the direct path, kPlotDb at the bottom. Waterfalls: one row per ping,
  // newest at the top.
  constexpr int kPlotLeft = 8;
  constexpr int kPlotW = kWidth - 16;
  constexpr int kPlotTop = 30;
  constexpr int kPlotBottom = 102;
  constexpr float kPlotDb = 60.0f;
  constexpr uint16_t kEcho = 0xBDF7;  // light grey
  constexpr uint16_t kGate = 0x0008;  // darker than the background
  static_assert(kPlotW == sonar::Waterfall::kCols, "one waterfall column per pixel");
  static_assert(kPlotBottom - kPlotTop == sonar::Waterfall::kRows, "one row per pixel");

  c.setTextDatum(lgfx::top_left);
  c.setFont(&fonts::FreeSansBold9pt7b);
  c.setTextColor(TFT_WHITE, kBg);
  c.drawString("Sonar", 8, 8);
  c.setFont(&fonts::Font2);
  if (sonar_recording_) {
    c.setTextColor(kError, kBg);
    c.drawString("REC", 66, 7);
  }
  c.setTextDatum(lgfx::top_center);
  c.setTextColor(kDim, kBg);
  const char* view_name = sonar_view_ == SonarView::kProfile ? "echoes"
                          : sonar_view_ == SonarView::kRoom  ? "vs room"
                                                             : "vs ping";
  c.drawString(view_name, 138, 7);  // clear of the near-change arrow
  c.setTextDatum(lgfx::top_right);
  c.setTextColor(kAccent, kBg);
  c.drawString(sonar::kBands[static_cast<std::size_t>(sonar_.band())].name, kWidth - 8, 7);

  const int gate_x = kPlotLeft + sonar::kGateStart * kPlotW / sonar::kRangeBins;
  c.fillRect(kPlotLeft, kPlotTop, gate_x - kPlotLeft, kPlotBottom - kPlotTop, kGate);

  const bool waterfall = sonar_view_ != SonarView::kProfile;
  const char* status = nullptr;
  if (!sonar_ok_) {
    status = "audio FAILED";
  } else if (sonar_warmup_ > 0) {
    status = "starting...";
  } else if (!sonar_.locked()) {
    status = "no echo lock";
  } else if (!sonar_avg_.full()) {
    status = "listening...";
  } else if (waterfall && !sonar_live_.calibrated()) {
    status = "keep still: learning the room";
  }
  if (status != nullptr) {
    c.setTextDatum(lgfx::middle_center);
    c.setTextColor(sonar_ok_ ? kDim : kError, kBg);
    c.drawString(status, kWidth / 2, (kPlotTop + kPlotBottom) / 2);
  } else if (waterfall) {
    const sonar::Waterfall& fall = sonar_view_ == SonarView::kRoom ? fall_room_ : fall_ping_;
    for (int age = 0; age < fall.rows(); ++age) {
      const uint8_t* row = fall.row(age);
      const int y = kPlotTop + age;
      for (int x = 0; x < kPlotW;) {  // runs of one level as one line
        const uint8_t level = row[x];
        int end = x + 1;
        while (end < kPlotW && row[end] == level) ++end;
        if (level > 0) c.drawFastHLine(kPlotLeft + x, y, end - x, change_color(level));
        x = end;
      }
    }
  } else {
    const float* cir = sonar_avg_.mean();
    const float* base = sonar_motion_.baseline();
    const float* noise = sonar_motion_.noise();
    const bool motion = sonar_motion_.calibrated();
    const float direct = std::fabs(cir[0]) > 0.0f ? std::fabs(cir[0]) : 1.0f;
    auto height = [&](float amplitude) {
      const float db = spectrum::db10(amplitude * amplitude / (direct * direct));
      const float h = (db + kPlotDb) / kPlotDb * static_cast<float>(kPlotBottom - kPlotTop);
      return h <= 0.0f
                 ? 0
                 : (h >= kPlotBottom - kPlotTop ? kPlotBottom - kPlotTop : static_cast<int>(h));
    };
    for (int x = 0; x < kPlotW; ++x) {
      const int k0 = x * sonar::kRangeBins / kPlotW;
      const int k1 = (x + 1) * sonar::kRangeBins / kPlotW;
      float echo = 0.0f, moved = 0.0f;
      for (int k = k0; k < k1; ++k) {
        echo = std::fmax(echo, std::fabs(cir[k]));
        // Orange only where the change clearly beats that bin's own wobble
        // (3x its still-room RMS), so noise doesn't light up everywhere.
        const float r = cir[k] - base[k];
        if (motion && k >= sonar::kGateStart && r * r > 9.0f * noise[k]) {
          moved = std::fmax(moved, std::fabs(r));
        }
      }
      const int he = height(echo);
      if (he > 0) c.drawFastVLine(kPlotLeft + x, kPlotBottom - he, he, kEcho);
      const int hm = height(moved);
      if (hm > 0) c.drawFastVLine(kPlotLeft + x, kPlotBottom - hm, hm, kAccent);
    }
  }
  c.drawFastHLine(kPlotLeft, kPlotBottom, kPlotW, kDim);
  const int near_bin = status == nullptr ? sonar_motion_.nearest_bin(kSonarMarkAbove) : -1;
  if (near_bin >= 0) {  // a small white arrow over the nearest change
    const int x = kPlotLeft + near_bin * kPlotW / sonar::kRangeBins;
    c.fillTriangle(x - 3, kPlotTop - 6, x + 3, kPlotTop - 6, x, kPlotTop - 1, TFT_WHITE);
  }

  c.setFont(&fonts::Font0);
  c.setTextColor(kDim, kBg);
  c.setTextDatum(lgfx::top_center);
  struct Mark {
    float m;
    const char* text;
  };
  for (const Mark& mk :
       {Mark{0.5f, "0.5m"}, Mark{1.0f, "1m"}, Mark{1.5f, "1.5m"}, Mark{2.0f, "2m"}}) {
    const int x =
        kPlotLeft + static_cast<int>(mk.m / sonar::kMetersPerBin) * kPlotW / sonar::kRangeBins;
    c.drawFastVLine(x, kPlotBottom + 1, 2, kDim);
    c.drawString(mk.text, x, kPlotBottom + 4);
  }

  char line[64];
  c.setTextDatum(lgfx::top_left);
  const float score = sonar_motion_.score();
  const int tenths = score > 999.0f ? 9999 : static_cast<int>(score * 10.0f + 0.5f);
  if (sonar_motion_.calibrated() && score > 999.0f) {
    std::snprintf(line, sizeof line, "motion >999x");
  } else if (sonar_motion_.calibrated()) {
    std::snprintf(line, sizeof line, "motion %d.%dx", tenths / 10, tenths % 10);
  } else {
    std::snprintf(line, sizeof line, "motion --");
  }
  c.drawString(line, 8, 115);
  const int in_pct = sonar_.rx_peak() * 100 / 32767;
  std::snprintf(line, sizeof line, "in %d%%", in_pct);
  c.setTextColor(in_pct >= 95 ? kError : kDim, kBg);
  c.drawString(line, 100, 115);
  c.setTextColor(near_bin >= 0 ? TFT_WHITE : kDim, kBg);
  c.setTextDatum(lgfx::top_right);
  if (near_bin >= 0) {
    const int cm = static_cast<int>(sonar::bin_to_m(static_cast<float>(near_bin)) * 100.0f + 0.5f);
    std::snprintf(line, sizeof line, "near %d.%02dm", cm / 100, cm % 100);
  } else {
    std::snprintf(line, sizeof line, "lag %d", sonar_.lag());
  }
  c.drawString(line, kWidth - 8, 115);
  c.setTextColor(kDim, kBg);
  c.setTextDatum(lgfx::top_left);
  std::snprintf(line, sizeof line, "vol %d%%  gain %ddB", sonar_volume_, sonar_gain_ * 3);
  c.drawString(line, 8, 125);
  c.setTextDatum(lgfx::top_right);
  c.drawString("v view  c relearn", kWidth - 8, 125);
}

float App::alarm_threshold(int sensitivity) {
  // Each step is ~1.4x: 9 trips on a light touch, 1 needs a big movement.
  static constexpr float kThresholds[9] = {40.0f, 28.0f, 20.0f, 14.0f, 10.0f,
                                           7.0f,  5.0f,  3.5f,  2.5f};
  if (sensitivity < 1) sensitivity = 1;
  if (sensitivity > 9) sensitivity = 9;
  return kThresholds[sensitivity - 1];
}

void App::open_alarm() {
  alarm_mode_ = true;
  alarm_count_ = 0;
  alarm_last_m_ = -1.0f;
  start_sonar_audio();
  enter_alarm_calibration();
}

void App::enter_alarm_calibration() {
  alarm_state_ = AlarmState::kCalibrating;
  alarm_hits_ = 0;
  alarm_motion_.reset();
  sonar_avg_.reset();
}

void App::on_alarm_key(char base) {
  if (base == keymap::kBackspace) {
    duplex_.stop();
    alarm_mode_ = false;
  } else if (base >= '1' && base <= '9') {
    alarm_sensitivity_ = base - '0';
  }
}

void App::update_alarm() {
  if (!sonar_ok_) return;
  if (!duplex_.read_frame(sonar_rx_.data(), sonar_rx_.size())) return;
  const float threshold = alarm_threshold(alarm_sensitivity_);
  switch (alarm_state_) {
    case AlarmState::kCalibrating:
      if (!sonar_ingest()) return;
      alarm_motion_.set_freeze_above(threshold);
      alarm_motion_.update(sonar_avg_.mean());
      if (alarm_motion_.calibrated()) alarm_state_ = AlarmState::kArmed;
      return;
    case AlarmState::kArmed: {
      if (!sonar_ingest()) return;
      alarm_motion_.set_freeze_above(threshold);
      alarm_motion_.update(sonar_avg_.mean());
      alarm_hits_ = alarm_motion_.score() > threshold ? alarm_hits_ + 1 : 0;
      if (alarm_hits_ < kAlarmTriggerFrames) return;
      // Where: the nearest clearly-changed window (half the threshold, at
      // least 2x still), else the strongest change.
      const float near_above = threshold / 2.0f > 2.0f ? threshold / 2.0f : 2.0f;
      const int bin = alarm_motion_.nearest_bin(near_above);
      alarm_last_m_ =
          sonar::bin_to_m(static_cast<float>(bin >= 0 ? bin : alarm_motion_.strongest_bin()));
      ++alarm_count_;
      alarm_state_ = AlarmState::kSiren;
      alarm_frames_ = 0;
      play_siren();
      return;
    }
    case AlarmState::kSiren:
      if (++alarm_frames_ < kAlarmSirenFrames) return;
      alarm_state_ = AlarmState::kCooldown;
      alarm_frames_ = 0;
      play_silence();
      return;
    case AlarmState::kCooldown:
      if (++alarm_frames_ < kAlarmCooldownFrames) return;
      play_chirps();
      enter_alarm_calibration();
      return;
  }
}

void App::render_alarm(lgfx::LGFX_Sprite& c) const {
  constexpr uint16_t kRed = 0xC000;
  constexpr uint16_t kGreen = 0x07E0;
  const bool siren = alarm_state_ == AlarmState::kSiren;
  const bool flash = siren && (alarm_frames_ / 5) % 2 == 0;  // blinks 2x a second
  const uint16_t bg = flash ? kRed : kBg;
  if (flash) {
    c.fillRect(1, 1, kWidth - 2, kHeight - 2, kRed);
  }

  c.setTextDatum(lgfx::top_left);
  c.setFont(&fonts::FreeSansBold9pt7b);
  c.setTextColor(TFT_WHITE, bg);
  c.drawString("Alarm", 8, 8);
  c.setFont(&fonts::Font2);
  c.setTextDatum(lgfx::top_right);
  c.setTextColor(kAccent, bg);
  char line[48];
  std::snprintf(line, sizeof line, "sensitivity %d", alarm_sensitivity_);
  c.drawString(line, kWidth - 8, 10);

  const char* big = nullptr;
  const char* small = nullptr;
  uint16_t big_color = TFT_WHITE;
  char where[32] = "";
  if (!sonar_ok_) {
    big = "audio FAILED", big_color = kError;
  } else {
    switch (alarm_state_) {
      case AlarmState::kCalibrating:
        big = "keep still...";
        small = "learning the room";
        break;
      case AlarmState::kArmed:
        big = "ARMED", big_color = kGreen;
        small = "move slowly...";
        break;
      case AlarmState::kSiren: {
        big = "MOVEMENT!";
        const int cm = static_cast<int>(alarm_last_m_ * 100.0f + 0.5f);
        std::snprintf(where, sizeof where, "at %d.%02d m", cm / 100, cm % 100);
        small = where;
        break;
      }
      case AlarmState::kCooldown:
        big = "re-arming...";
        break;
    }
  }
  c.setTextDatum(lgfx::middle_center);
  c.setFont(&fonts::FreeSansBold12pt7b);
  c.setTextColor(big_color, bg);
  c.drawString(big, kWidth / 2, 50);
  if (small != nullptr) {
    c.setFont(&fonts::Font2);
    c.setTextColor(siren ? TFT_WHITE : kDim, bg);
    c.drawString(small, kWidth / 2, 74);
  }

  // Motion meter: the threshold sits in the middle; full = twice it.
  constexpr int kMeterX = 8, kMeterY = 90, kMeterW = kWidth - 16, kMeterH = 10;
  const float threshold = alarm_threshold(alarm_sensitivity_);
  const bool live = alarm_state_ == AlarmState::kArmed;
  float fill = live ? alarm_motion_.score() / (2.0f * threshold) : 0.0f;
  if (fill > 1.0f) fill = 1.0f;
  c.drawRect(kMeterX, kMeterY, kMeterW, kMeterH, kDim);
  const int w = static_cast<int>(fill * static_cast<float>(kMeterW - 2));
  if (w > 0) {
    c.fillRect(kMeterX + 1, kMeterY + 1, w, kMeterH - 2, fill >= 0.5f ? kError : kAccent);
  }
  c.drawFastVLine(kMeterX + kMeterW / 2, kMeterY - 2, kMeterH + 4, TFT_WHITE);

  c.setFont(&fonts::Font0);
  c.setTextDatum(lgfx::top_left);
  c.setTextColor(siren ? TFT_WHITE : kDim, bg);
  if (alarm_last_m_ >= 0.0f) {
    const int cm = static_cast<int>(alarm_last_m_ * 100.0f + 0.5f);
    std::snprintf(line, sizeof line, "alarms %d, last at %d.%02d m", alarm_count_, cm / 100,
                  cm % 100);
  } else {
    std::snprintf(line, sizeof line, "alarms %d", alarm_count_);
  }
  c.drawString(line, 8, 108);
  c.drawString("1-9 sensitivity", 8, 123);
  c.setTextDatum(lgfx::top_right);
  c.drawString("del: back", kWidth - 8, 123);
}

void App::open_ping() {
  ping_mode_ = true;
  ping_stats_.reset();
  ping_start_ms_ = clock_.millis();
  wifi_ok_ = wifi_.start(kPingTarget);
  wifi_status_ = wifi_.status();
}

void App::on_ping_key(char base) {
  if (base == keymap::kBackspace) {
    wifi_.stop();
    ping_mode_ = false;
  } else if (base == 'r') {
    if (!wifi_ok_ || wifi_status_.state == hal::WifiState::kFailed) {
      wifi_.stop();
      ping_stats_.reset();
      ping_start_ms_ = clock_.millis();
      wifi_ok_ = wifi_.start(kPingTarget);
      wifi_status_ = wifi_.status();
    } else {
      ping_stats_.reset();
    }
  }
}

void App::update_ping() {
  wifi_status_ = wifi_.status();
  hal::PingSample sample{};
  for (int guard = 0; guard < 32; ++guard) {
    if (!wifi_.poll_ping(sample)) break;
    ping_stats_.record(sample);
  }
}

void App::render_ping(lgfx::LGFX_Sprite& c) const {
  constexpr uint16_t kGreen = 0x07E0;
  constexpr uint16_t kGuide = 0x2104;
  constexpr int kPlotLeft = 8;
  constexpr int kPlotW = kWidth - 16;  // 224 px = 56 bars * 4 px
  constexpr int kPlotTop = 49;
  constexpr int kPlotBottom = 85;
  constexpr int kBarPitch = 4;
  static_assert(kPlotW == static_cast<int>(ping_stats::kHistory) * kBarPitch,
                "one bar slot per history entry");

  c.setTextDatum(lgfx::top_left);
  c.setFont(&fonts::FreeSansBold9pt7b);
  c.setTextColor(TFT_WHITE, kBg);
  c.drawString("Ping", 8, 7);

  c.setFont(&fonts::Font2);
  c.setTextDatum(lgfx::top_right);
  c.setTextColor(kAccent, kBg);
  c.drawString(kPingTarget, kWidth - 8, 8);

  char line[64];
  const hal::WifiState st = wifi_status_.state;
  const bool failed = !wifi_ok_ || st == hal::WifiState::kFailed;

  // Row A: SSID on the left, RSSI or connection state on the right.
  c.setFont(&fonts::Font0);
  c.setTextDatum(lgfx::top_left);
  if (st == hal::WifiState::kUnconfigured) {
    c.setTextColor(kError, kBg);
    c.drawString("SSID not set", 8, 28);
  } else {
    std::string ssid = wifi_status_.ssid;
    if (ssid.size() > 24) ssid = ssid.substr(0, 22) + "..";
    c.setTextColor(TFT_WHITE, kBg);
    c.drawString(ssid.empty() ? "(no SSID)" : ssid.c_str(), 8, 28);
  }

  c.setTextDatum(lgfx::top_right);
  if (st == hal::WifiState::kConnected && wifi_status_.rssi_dbm != 0) {
    const uint16_t rssi_color = wifi_status_.rssi_dbm >= -65   ? kGreen
                                : wifi_status_.rssi_dbm >= -80 ? kAccent
                                                               : kError;
    c.setTextColor(rssi_color, kBg);
    std::snprintf(line, sizeof line, "%d dBm", wifi_status_.rssi_dbm);
    c.drawString(line, kWidth - 8, 28);
  } else if (st == hal::WifiState::kConnected) {
    c.setTextColor(kGreen, kBg);
    c.drawString("connected", kWidth - 8, 28);
  } else if (st == hal::WifiState::kConnecting) {
    c.setTextColor(kAccent, kBg);
    c.drawString("joining...", kWidth - 8, 28);
  } else if (st == hal::WifiState::kUnconfigured) {
    c.setTextColor(kError, kBg);
    c.drawString("unconfigured", kWidth - 8, 28);
  } else if (failed) {
    c.setTextColor(kError, kBg);
    c.drawString("failed", kWidth - 8, 28);
  }

  // Row B: local IP / elapsed / failure detail on the left, TTL or retry note on the right.
  c.setTextDatum(lgfx::top_left);
  if (st == hal::WifiState::kConnected && wifi_status_.ip[0] != '\0') {
    c.setTextColor(kDim, kBg);
    std::snprintf(line, sizeof line, "ip %s", wifi_status_.ip);
    c.drawString(line, 8, 38);
  } else if (st == hal::WifiState::kConnecting) {
    const uint32_t elapsed = clock_.millis() - ping_start_ms_;
    c.setTextColor(kDim, kBg);
    std::snprintf(line, sizeof line, "elapsed %lu.%lus", static_cast<unsigned long>(elapsed / 1000),
                  static_cast<unsigned long>((elapsed / 100) % 10));
    c.drawString(line, 8, 38);
  } else if (st == hal::WifiState::kUnconfigured) {
    c.setTextColor(kDim, kBg);
    c.drawString("firmware/wifi_config.local.hpp", 8, 38);
  } else if (failed && wifi_status_.detail[0] != '\0') {
    c.setTextColor(kError, kBg);
    c.drawString(wifi_status_.detail, 8, 38);
  }

  c.setTextDatum(lgfx::top_right);
  c.setTextColor(kDim, kBg);
  if (ping_stats_.received() > 0) {
    std::snprintf(line, sizeof line, "ttl %u", static_cast<unsigned>(ping_stats_.last_ttl()));
    c.drawString(line, kWidth - 8, 38);
  } else if (st == hal::WifiState::kConnecting && wifi_status_.detail[0] != '\0') {
    c.drawString(wifi_status_.detail, kWidth - 8, 38);
  }

  // Live RTT bar chart (newest on the right; red full-height bar = timeout).
  c.drawFastHLine(kPlotLeft, kPlotBottom, kPlotW, kDim);

  const std::size_t count = ping_stats_.history_count();
  if (count == 0) {
    c.setTextDatum(lgfx::middle_center);
    if (st == hal::WifiState::kUnconfigured) {
      c.setFont(&fonts::Font0);
      c.setTextColor(kDim, kBg);
      c.drawString("Copy wifi_config.hpp.example", kWidth / 2, 61);
      c.drawString("to wifi_config.local.hpp", kWidth / 2, 73);
    } else {
      c.setFont(&fonts::Font2);
      const char* msg = !wifi_ok_                          ? "WiFi start FAILED"
                        : st == hal::WifiState::kFailed    ? "WiFi disconnected"
                        : st == hal::WifiState::kConnected ? "Waiting for reply..."
                                                           : "Joining WiFi...";
      c.setTextColor(failed ? kError : kDim, kBg);
      c.drawString(msg, kWidth / 2, (kPlotTop + kPlotBottom) / 2);
    }
  } else {
    c.drawFastHLine(kPlotLeft, (kPlotTop + kPlotBottom) / 2, kPlotW, kGuide);
    const uint32_t scale = ping_stats_.scale_ms();
    const int plot_h = kPlotBottom - kPlotTop;
    for (std::size_t i = 0; i < count; ++i) {
      const ping_stats::Entry e = ping_stats_.history(i);
      const int slot = static_cast<int>(ping_stats::kHistory - count + i);
      const int x = kPlotLeft + slot * kBarPitch;
      if (!e.ok) {
        c.fillRect(x, kPlotTop, kBarPitch - 1, plot_h, kError);
      } else {
        int h = static_cast<int>((static_cast<uint64_t>(e.rtt_ms) * plot_h + scale / 2) / scale);
        if (h < 2) h = 2;
        if (h > plot_h) h = plot_h;
        c.fillRect(x, kPlotBottom - h, kBarPitch - 1, h, kAccent);
      }
    }
    c.setFont(&fonts::Font0);
    c.setTextDatum(lgfx::top_left);
    c.setTextColor(kDim, kBg);
    std::snprintf(line, sizeof line, "%lums", static_cast<unsigned long>(scale));
    c.drawString(line, kPlotLeft, kPlotTop);
  }

  // Live statistics rows.
  c.setFont(&fonts::Font0);
  c.setTextDatum(lgfx::top_left);
  if (!ping_stats_.has_sample()) {
    c.setTextColor(kDim, kBg);
    c.drawString("last --", 8, 90);
  } else if (ping_stats_.last_ok()) {
    c.setTextColor(TFT_WHITE, kBg);
    std::snprintf(line, sizeof line, "last %lums",
                  static_cast<unsigned long>(ping_stats_.last_rtt_ms()));
    c.drawString(line, 8, 90);
  } else {
    c.setTextColor(kError, kBg);
    c.drawString("last TIMEOUT", 8, 90);
  }

  c.setTextColor(kDim, kBg);
  if (ping_stats_.received() >= 2) {
    const int jit10 = static_cast<int>(ping_stats_.jitter_ms() * 10.0f + 0.5f);
    std::snprintf(line, sizeof line, "jit %d.%dms", jit10 / 10, jit10 % 10);
  } else {
    std::snprintf(line, sizeof line, "jit --");
  }
  c.drawString(line, 92, 90);

  c.setTextDatum(lgfx::top_right);
  if (ping_stats_.sent() > 0) {
    const int loss10 = static_cast<int>(ping_stats_.loss_pct() * 10.0f + 0.5f);
    c.setTextColor(ping_stats_.lost() > 0 ? kError : kGreen, kBg);
    std::snprintf(line, sizeof line, "loss %d.%d%%", loss10 / 10, loss10 % 10);
  } else {
    c.setTextColor(kDim, kBg);
    std::snprintf(line, sizeof line, "loss --");
  }
  c.drawString(line, kWidth - 8, 90);

  c.setTextDatum(lgfx::top_left);
  c.setTextColor(kDim, kBg);
  if (ping_stats_.received() > 0) {
    const int avg10 = static_cast<int>(ping_stats_.avg_rtt_ms() * 10.0f + 0.5f);
    std::snprintf(line, sizeof line, "min %lu  avg %d.%d  max %lu ms",
                  static_cast<unsigned long>(ping_stats_.min_rtt_ms()), avg10 / 10, avg10 % 10,
                  static_cast<unsigned long>(ping_stats_.max_rtt_ms()));
  } else {
    std::snprintf(line, sizeof line, "min --  avg --  max --");
  }
  c.drawString(line, 8, 101);

  std::snprintf(line, sizeof line, "tx %lu  rx %lu  drop %lu",
                static_cast<unsigned long>(ping_stats_.sent()),
                static_cast<unsigned long>(ping_stats_.received()),
                static_cast<unsigned long>(ping_stats_.lost()));
  c.drawString(line, 8, 112);

  if (ping_stats_.has_sample()) {
    c.setTextDatum(lgfx::top_right);
    std::snprintf(line, sizeof line, "seq %u", static_cast<unsigned>(ping_stats_.last_seq()));
    c.drawString(line, kWidth - 8, 112);
    c.setTextDatum(lgfx::top_left);
  }

  if (st != hal::WifiState::kUnconfigured) {
    c.drawString(failed ? "r: retry" : "r: reset", 8, 123);
  }
  c.setTextDatum(lgfx::top_right);
  c.drawString("del: back", kWidth - 8, 123);
}
